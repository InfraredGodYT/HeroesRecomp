// Boot-loop helper: when the game crashes with an access violation inside our own exe, write the details to the log
// before anything else runs. The normal crash handler (main.cpp, SetUnhandledExceptionFilter) didn't write a .dmp
// for crash 11, so this doesn't depend on it.
//
// What it logs:
//  - the host code address as an exe offset (look it up with llvm-symbolizer, see docs/notes.md)
//  - the bad address, and if it's inside guest memory, the GUEST address (what the game code tried to read/write)
//  - every host register that looks like it points at the guest CPU state (X86Context), with the guest registers.
//    The recompiled code keeps `ctx` in some host register, but which one varies, so we try them all.
//
// C++ notes:
//  - AddVectoredExceptionHandler registers a callback Windows calls first on every exception (like a global
//    `process.on("uncaughtException")` in Node, but it runs before any try/except gets a chance).
//  - `static const PVOID s_handler = ...` runs once when the program starts (a "static initializer"),
//    so no other file needs to call anything.
//  - __try/__except is Windows "structured exception handling": it lets us read memory that might not exist
//    without crashing again (like pcall in Lua).

#ifdef _WIN32
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <kernel/memory.h>
#include <os/logger.h>

// True if [p, p+size) is committed, readable memory. VirtualQuery asks Windows about a memory range without
// touching it, so this can't fault. (__try/__except didn't work here: clang-cl only reliably catches hardware
// faults across function calls unless async exceptions are enabled.)
static bool Heroes_IsReadable(uintptr_t p, size_t size)
{
	while (size > 0)
	{
		MEMORY_BASIC_INFORMATION mbi{};
		if (VirtualQuery(reinterpret_cast<LPCVOID>(p), &mbi, sizeof(mbi)) == 0 || mbi.State != MEM_COMMIT)
			return false;
		if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))
			return false;
		const uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
		if (regionEnd - p >= size)
			return true;
		size -= regionEnd - p;
		p = regionEnd;
	}
	return true;
}

// Copy 8 guest registers (eax..esp, 8 bytes each in X86Context) from a host address that may be invalid.
static bool Heroes_TryReadGuestRegs(uintptr_t p, uint32_t (&out)[8])
{
	if (!Heroes_IsReadable(p, 64))
		return false;
	for (int i = 0; i < 8; i++)
		out[i] = *reinterpret_cast<const volatile uint32_t*>(p + i * 8);
	return true;
}

// Read one guest u32 safely; returns 0xDEADDEAD if the address isn't readable.
static uint32_t Heroes_TryReadGuestU32(uint32_t guestAddr)
{
	const uintptr_t p = reinterpret_cast<uintptr_t>(g_memory.base) + guestAddr;
	if (!Heroes_IsReadable(p, 4))
		return 0xDEADDEAD;
	return *reinterpret_cast<const volatile uint32_t*>(p);
}

// Set while the logger runs: its own safe probes above fault on purpose, and Windows calls vectored
// handlers for those too (before the __except). `thread_local` = one copy per thread.
static thread_local bool t_inCrashLogger = false;

static LONG CALLBACK Heroes_CrashLogger(EXCEPTION_POINTERS* ep)
{
	if (t_inCrashLogger)
		return EXCEPTION_CONTINUE_SEARCH;

	const EXCEPTION_RECORD* r = ep->ExceptionRecord;
	const CONTEXT* c = ep->ContextRecord;
	if (r->ExceptionCode != EXCEPTION_ACCESS_VIOLATION)
		return EXCEPTION_CONTINUE_SEARCH;

	// Only crashes in our own exe. Graphics drivers may fault on purpose inside their own __try blocks.
	const uintptr_t exeBase = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
	HMODULE faultModule = nullptr;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<LPCWSTR>(c->Rip), &faultModule);
	if (reinterpret_cast<uintptr_t>(faultModule) != exeBase)
		return EXCEPTION_CONTINUE_SEARCH;

	static std::atomic<int> s_logged{0};
	if (s_logged.fetch_add(1) >= 3) // a few is enough; avoid flooding if something loops
		return EXCEPTION_CONTINUE_SEARCH;
	t_inCrashLogger = true;

	const uintptr_t guestBase = reinterpret_cast<uintptr_t>(g_memory.base);
	const uintptr_t badAddr = r->NumberParameters >= 2 ? r->ExceptionInformation[1] : 0;
	const char* kind = r->NumberParameters >= 1 ? (r->ExceptionInformation[0] == 1 ? "write" : r->ExceptionInformation[0] == 8 ? "execute" : "read") : "?";

	LOGFN_ERROR("[crash] access violation ({}) in HeroesRecomp.exe+0x{:X}, thread {}", kind, c->Rip - exeBase, GetCurrentThreadId());
	if (badAddr >= guestBase && badAddr - guestBase < 0x100000000ull)
		LOGFN_ERROR("[crash] bad address is GUEST 0x{:08X}", static_cast<uint32_t>(badAddr - guestBase));
	else
		LOGFN_ERROR("[crash] bad address is host 0x{:X} (not guest memory)", badAddr);

	const struct { const char* name; DWORD64 v; } regs[] = {
		{"rax", c->Rax}, {"rbx", c->Rbx}, {"rcx", c->Rcx}, {"rdx", c->Rdx}, {"rsi", c->Rsi}, {"rdi", c->Rdi},
		{"rbp", c->Rbp}, {"rsp", c->Rsp}, {"r8", c->R8}, {"r9", c->R9}, {"r10", c->R10}, {"r11", c->R11},
		{"r12", c->R12}, {"r13", c->R13}, {"r14", c->R14}, {"r15", c->R15},
	};
	for (const auto& reg : regs)
	{
		LOGFN_ERROR("[crash]   host {} = 0x{:X}", reg.name, reg.v);
		// A pointer to X86Context is a host pointer (outside guest memory) whose guest esp (7th register) looks sane.
		uint32_t g[8];
		if (reg.v < 0x10000 || (reg.v >= guestBase && reg.v - guestBase < 0x100000000ull) || !Heroes_TryReadGuestRegs(reg.v, g))
			continue;
		if (g[7] < 0x10000 || g[7] >= 0xFD000000) // esp must be a plausible guest stack address
			continue;
		LOGFN_ERROR("[crash]     if {} = &ctx: eax={:08X} ebx={:08X} ecx={:08X} edx={:08X} esi={:08X} edi={:08X} ebp={:08X} esp={:08X}",
			reg.name, g[0], g[1], g[2], g[3], g[4], g[5], g[6], g[7]);
	}

	t_inCrashLogger = false;
	fflush(stdout);
	return EXCEPTION_CONTINUE_SEARCH; // let the normal crash handling run afterwards
}

static const PVOID s_heroesCrashLogger = AddVectoredExceptionHandler(1, Heroes_CrashLogger);

// Called by recompiled code built with HEROES_X87_ASSUME_CHECK=ON when an x87 stack-depth assumption is wrong:
// the guest FPU stack isn't as deep as the recompiler expected at that point. `function` is the recompiled
// function (sub_XXXXXX) and `line` the line in its x86_recomp.N.cpp (out/build/heroes-local/HeroesRecompLib/x86).
// `extern "C"` = plain C symbol name, so the generated code can find it; `[[noreturn]]` = never returns.
extern "C" [[noreturn]] void x87_assume_failed(const char* function, int line)
{
	LOGFN_ERROR("[crash] x87 stack depth assumption failed in {} (generated line {})", function, line);
	fflush(stdout);
	abort();
}

// CRI middleware errors (added 2026-12-04). CRI's error reporters
// (sub_2F0000 / sub_2F0040, ADXERR_CallErrFunc1/2) copy every message into one guest buffer at 0x6531C0
// (e.g. "E8101202 ADXT_StartAfs: can't open <file>"). Called once per presented frame: logs a new message and
// clears its first byte, so a repeated error is logged again. Only touches guest memory: no recompiled code changes.
void Heroes_PollCriError()
{
	constexpr uint32_t kCriErrorBuffer = 0x6531C0;
	char* text = reinterpret_cast<char*>(g_memory.base) + kCriErrorBuffer;
	if (text[0] == '\0')
		return;
	char copy[257];
	memcpy(copy, text, 256);
	copy[256] = '\0';
	text[0] = '\0';
	LOGFN_WARNING("[cri] {}", copy);
}
#endif
