#include <stdafx.h>
#include "heap.h"
#include "memory.h"
#include "function.h"
#include "x86_context.h"
#include <os/logger.h>

constexpr size_t XBE_END_ADDR = 0x006A1000ull;
constexpr size_t HEAP_BEGIN = XBE_END_ADDR + 0x1000000; //Start heap way after XBE
constexpr size_t HEAP_END = 0xA0000000;

// The physical heap has to stop before the hardware apertures, otherwise we will
// risk a memory overflow on top of the NV2A register region.
constexpr size_t PHYSICAL_HEAP_END = NV2A_APERTURE_BASE;

extern uint8_t* g_nv2aPtr;

// Heroes debugging aid (crash 14: o1heap free list corrupted). Tracks live blocks so a free of a pointer the heap
// never handed out (double free, NULL, static buffer, pointer into a block) is logged and skipped instead of
// corrupting o1heap's free lists, and runs o1heap's own consistency check after every operation.
// Costs a hash-set lookup per alloc/free. Set to false once the game is stable.
#include <map>
static constexpr bool kHeroesHeapCheck = true;
static std::map<void*, size_t> s_liveRegular, s_livePhysical; // block start -> requested size (ordered, to find the block containing a pointer)
static int s_heapReports = 0;

static uint32_t HeroesGuest(void* p) { return g_memory.IsInMemoryRange(p) ? g_memory.MapVirtual(p) : 0u; }

static void HeroesHeapReport(const char* what, void* ptr)
{
	if (s_heapReports++ >= 50)
		return;
	// Which live block (if any) contains this pointer?
	std::string inside = "not inside any live block";
	auto it = s_liveRegular.upper_bound(ptr);
	if (it != s_liveRegular.begin())
	{
		--it;
		if ((uint8_t*)ptr < (uint8_t*)it->first + it->second)
			inside = fmt::format("inside live block guest 0x{:08X} size 0x{:X} (+0x{:X})", HeroesGuest(it->first), it->second,
				(uint8_t*)ptr - (uint8_t*)it->first);
		else
			inside = fmt::format("after block guest 0x{:08X} size 0x{:X}", HeroesGuest(it->first), it->second);
	}
	LOGFN_ERROR("[heap] {} guest 0x{:08X}: {}", what, HeroesGuest(ptr), inside);
}

static void HeroesHeapCheckInvariants(O1HeapInstance* h, const char* after, void* ptr)
{
	static bool s_reported = false;
	if (!s_reported && !o1heapDoInvariantsHold(h))
	{
		s_reported = true;
		HeroesHeapReport(after, ptr);
		LOGFN_ERROR("[heap] o1heap invariants broken right after the operation above: memory was overwritten before it");
	}
}

void Heap::Init()
{
	if (heap != nullptr)
	{
		return;
	}

	LOG_UTILITY("Initializing Heap...");
	heap = o1heapInit(g_memory.Translate(HEAP_BEGIN), HEAP_END - HEAP_BEGIN);
	physicalHeap = o1heapInit(g_memory.Translate(HEAP_END), PHYSICAL_HEAP_END - HEAP_END);
	LOGFN("Regular Heap: guest 0x{:08X} - 0x{:08X}", HEAP_BEGIN, HEAP_END);
	LOGFN("Physical Heap: guest 0x{:08X} - 0x{:08X}", HEAP_END, PHYSICAL_HEAP_END);

	// The game gets this pointer from D3DK::CMiniport::MapRegisters and then
	// addresses NV2A registers off it.
	g_nv2aPtr = (uint8_t*)g_memory.Translate(NV2A_APERTURE_BASE);
	LOGFN("NV2A aperture: guest 0x{:08X} - 0x{:08X}", NV2A_APERTURE_BASE, NV2A_APERTURE_BASE + NV2A_APERTURE_SIZE);
	LOG_UTILITY("Heap and Physical Heap Initialized");
}

void* Heap::Alloc(size_t size)
{
	std::lock_guard lock(mutex);
	void* ptr = o1heapAllocate(heap, std::max<size_t>(1, size));
	//printf("[ALLOC] %p (size: 0x%zX)\n", ptr, size);
	if constexpr (kHeroesHeapCheck)
	{
		if (ptr) s_liveRegular[ptr] = size;
		HeroesHeapCheckInvariants(heap, "alloc returned", ptr);
	}
	return ptr;
}

void* Heap::AllocPhysical(size_t size, size_t alignment)
{
	size = std::max<size_t>(1, size);
	alignment = alignment == 0 ? 0x1000 : std::max<size_t>(16, alignment);

	std::lock_guard lock(physicalMutex);

	void* ptr = o1heapAllocate(physicalHeap, size + alignment);
	size_t aligned = ((size_t)ptr + alignment) & ~(alignment - 1);

	*((void**)aligned - 1) = ptr;
	*((size_t*)aligned - 2) = size + O1HEAP_ALIGNMENT;

	if constexpr (kHeroesHeapCheck)
	{
		s_livePhysical[(void*)aligned] = size;
		HeroesHeapCheckInvariants(physicalHeap, "physical alloc returned", (void*)aligned);
	}

	//printf("[ALLOCPHYSICAL] %p ( aligned: 0x%zX, size: 0x%zX)\n", ptr, aligned, size);

	return (void*)aligned;
}

void Heap::Free(void* ptr)
{

	// Check if pointer is in physical heap region
	if (ptr >= physicalHeap)
	{
		//printf("[FREE PHYSICAL] ptr: %p\n", ptr);
		std::lock_guard lock(physicalMutex);
		if constexpr (kHeroesHeapCheck)
		{
			if (s_livePhysical.erase(ptr) == 0) { HeroesHeapReport("free of unknown physical pointer (skipped)", ptr); return; }
		}
		o1heapFree(physicalHeap, *((void**)ptr - 1));
		if constexpr (kHeroesHeapCheck) HeroesHeapCheckInvariants(physicalHeap, "physical free of", ptr);
	}
	else
	{
		//printf("[FREE REGULAR] ptr: %p\n", ptr);
		std::lock_guard lock(mutex);
		if constexpr (kHeroesHeapCheck)
		{
			if (s_liveRegular.erase(ptr) == 0) { HeroesHeapReport("free of unknown pointer (skipped)", ptr); return; }
		}
		o1heapFree(heap, ptr);
		if constexpr (kHeroesHeapCheck) HeroesHeapCheckInvariants(heap, "free of", ptr);
	}

}

size_t Heap::Size(void* ptr)
{
	if (ptr)
		return *((size_t*)ptr - 2) - O1HEAP_ALIGNMENT; // relies on fragment header in o1heap.c

	return 0;
}

uint32_t RtlAllocateHeap(uint32_t heapHandle, uint32_t flags, uint32_t size)
{
	auto sizeAdjust = (size + 31) & 0xFFFFFFF0;

	void* ptr = g_userHeap.Alloc(sizeAdjust);

	if ((flags & 0x8) != 0)
		memset(ptr, 0, size);

	assert(ptr);
	return g_memory.MapVirtual(ptr);
}

uint32_t RtlReAllocateHeap(uint32_t heapHandle, uint32_t flags, uint32_t memoryPointer, uint32_t size)
{
	void* ptr = g_userHeap.Alloc(size);
	if ((flags & 0x8) != 0)
		memset(ptr, 0, size);

	if (memoryPointer != 0)
	{
		void* oldPtr = g_memory.Translate(memoryPointer);
		memcpy(ptr, oldPtr, std::min<size_t>(size, g_userHeap.Size(oldPtr)));
		g_userHeap.Free(oldPtr);
	}

	assert(ptr);
	return g_memory.MapVirtual(ptr);
}

uint32_t RtlFreeHeap(uint32_t heapHandle, uint32_t flags, uint32_t memoryPointer)
{
	if (memoryPointer != NULL)
		g_userHeap.Free(g_memory.Translate(memoryPointer));

	return TRUE;
}

uint32_t RtlSizeHeap(uint32_t heapHandle, uint32_t flags, uint32_t memoryPointer)
{
	if (memoryPointer != NULL)
		return (uint32_t)g_userHeap.Size(g_memory.Translate(memoryPointer));

	return 0;
}

uint32_t XAllocMem(uint32_t size, uint32_t flags)
{
	void* ptr = (flags & 0x80000000) != 0 ?
		g_userHeap.AllocPhysical(size, (1ull << ((flags >> 24) & 0xF))) :
		g_userHeap.Alloc(size);

	if ((flags & 0x40000000) != 0)
		memset(ptr, 0, size);

	assert(ptr);
	return g_memory.MapVirtual(ptr);
}

void XAPILIB_XMemFree_r(int hMem, int flag)
{
	g_userHeap.Free(g_memory.Translate(hMem));
}

uint32_t XAPILIB_VirtualAlloc_r(int baseAddr, int size, int allocType, int protect)
{
	return g_memory.MapVirtual(g_userHeap.Alloc(size));
}

//heap alloc memory

uint32_t AllocateHeap_r(int a1, uint32_t a2, uint32_t size, int a4, int a5, uint32_t Src)
{
	return g_memory.MapVirtual(g_userHeap.Alloc(size));
}

// Heroes: RtlDestroyHeap counterpart to AllocateHeap_r (Shadow never destroys a heap, so upstream has no hook).
// AllocateHeap_r hands out a plain host block as the "heap handle", so the original RtlDestroyHeap would walk
// garbage (crash 7: read at guest 0x40F). Free the handle block; return NULL = success, like RtlDestroyHeap.
// Blocks allocated "in" that heap come from g_userHeap and are not freed here (the original would release them).
// @address 0x276286 (called by HeapDestroy 0x2781A1)
// @original sub_276286 (RtlDestroyHeap)
// @status partial
// @tested builds only
uint32_t RtlDestroyHeap_r(uint32_t heapHandle)
{
	if (heapHandle)
		g_userHeap.Free(g_memory.Translate(heapHandle));
	return 0;
}

void free_r(uint32_t mem)
{
	g_userHeap.Free(g_memory.Translate(mem));
}

char FreeBlock(uint32_t heapPtr, int flag, uint32_t mem)
{
	// Heroes fix: freeing NULL is legal and must do nothing (Translate(0) would free the guest memory base).
	if (mem == 0)
		return 1;
	g_userHeap.Free(g_memory.Translate(mem));
	return 0;
}

int XAPILIB_VirtualFree_r(int baseAddr, int size, int allocType)
{
	if (size)
		g_userHeap.Free(g_memory.Translate(size));
	return 0;
}

//create heap
// Heroes: RtlCreateHeap/RtlAllocateHeap/RtlReAllocateHeap/FreeBlock confirmed in Ghidra 2026-11-28: same decompiled
// body as Shadow's (same size, same SEH frame 0x68/0x5c). Shadow -> Heroes: 2ABFCB->276C91, 2AC3EF->2770B5,
// 2ACD5E->277A24, 2ACB6A->277830. Without the RtlCreateHeap hook the original heap code runs and crashes at
// startup (writes through a null heap base: the host's NtAllocateVirtualMemory doesn't serve it).
// Heroes fix (crash 12): RtlCreateHeap is stdcall (original ends `ret 0x18`), so the hook must pop its 6 arguments.
// Upstream uses the cdecl GUEST_FUNCTION_HOOK; Shadow's callers restore ESP from EBP so it never showed. Heroes'
// HeapCreate (sub_278152) pops ESI/EBP right after the call, so the stack ended up 0x18 short and EBP = 0, which
// shifted main()'s locals: RenderWare got a present-parameters pointer 0x18 too low (bad back/depth buffer formats).
// Checked for every hook by tools/xbe_tools/hook_abi_audit.py.
GUEST_FUNCTION_HOOK_STDCALL(sub_276C91, AllocateHeap_r);

GUEST_FUNCTION_HOOK_STDCALL(sub_2770B5, RtlAllocateHeap);
GUEST_FUNCTION_HOOK_STDCALL(sub_277A24, RtlReAllocateHeap); //will get called by realloc too
GUEST_FUNCTION_HOOK_STDCALL(sub_276286, RtlDestroyHeap_r); // Heroes-only, see RtlDestroyHeap_r
// Heroes: RtlSizeHeap (reads the block header at ptr-0x0B/-0x10/-0x18), called by sub_27E335. The host already
// had RtlSizeHeap; Shadow never hooked it. Found by the heap entry-point audit (tools/ghidra_scripts/EntryPoints.java).
GUEST_FUNCTION_HOOK_STDCALL(sub_276713, RtlSizeHeap);
#if 0 // HEROES-TODO: Heroes doesn't link XAPI VirtualAlloc (Shadow sub_2ADA9A); every NtAllocateVirtualMemory caller is heap-internal
GUEST_FUNCTION_HOOK_STDCALL(sub_2ADA9A, XAPILIB_VirtualAlloc_r);
#endif // HEROES-TODO

//GUEST_FUNCTION_HOOK(sub_37E229, free_r);
GUEST_FUNCTION_HOOK_STDCALL(sub_27A035, XAPILIB_XMemFree_r);
GUEST_FUNCTION_HOOK_STDCALL(sub_277830, FreeBlock);
#if 0 // HEROES-TODO: Heroes doesn't link XAPI VirtualFree (Shadow sub_2ADAC8); every NtFreeVirtualMemory caller is heap-internal
GUEST_FUNCTION_HOOK_STDCALL(sub_2ADAC8, XAPILIB_VirtualFree_r);
#endif // HEROES-TODO

GUEST_FUNCTION_HOOK_STDCALL(sub_2781BD, RtlFreeHeap);