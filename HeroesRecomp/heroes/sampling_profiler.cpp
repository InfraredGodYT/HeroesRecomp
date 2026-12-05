// Heroes sampling profiler (2026-12-01: loads take longer than on Dolphin, and [loadprof] showed that file reads and
// texture uploads are only milliseconds, so the time is in the game's own code or in waits).
//
// Press F10 to start, F10 again to stop. While running, a background thread samples every thread of the process
// about once per millisecond: it suspends the thread, reads its instruction pointer, and resumes it. On stop,
// profile_<n>.txt is written next to the exe:
//   <thread id> <kind> <count> <rva> <rva> ...   (addresses relative to HeroesRecomp.exe, innermost frame first)
// The addresses are the frames of the thread's call stack that lie inside the exe, found with Windows' unwind data.
// kind "run" = the thread was executing inside the exe; kind "wait" = it was in Windows/driver code (usually
// sleeping or waiting), and the frames say which host and game functions are waiting.
// tools/xbe_tools/profsym.py turns the addresses into function names (sub_XXXXXX = recompiled game code).
//
// Safety: a suspended thread may hold a lock (e.g. the heap's) that the profiler would need, so nothing is
// allocated while a thread is suspended; samples go to a fixed buffer and are counted after it resumes.
//
// C++ notes: std::atomic<bool> is a flag safe to read/write from several threads; std::thread runs a function on a
// new OS thread (like starting a coroutine that really runs in parallel).

#include <windows.h>
#include <tlhelp32.h>
#include <array>
#include <atomic>
#include <cstdio>
#include <map>
#include <thread>
#include <tuple>
#include <vector>
#include <algorithm>
#include <fmt/format.h>
#include <os/logger.h>

namespace SamplingProfiler
{
	static std::atomic<bool> s_running{false};
	static std::thread s_thread;
	static int s_captureCount = 0;

	// Up to this many frames inside HeroesRecomp.exe are kept per sample (call chain from the innermost outward).
	// Offline, profsym.py picks the first host function (what it is doing/waiting in) and the first recompiled game
	// function (sub_XXXXXX, which game code is doing it).
	static constexpr int kFrames = 8;
	struct Sample
	{
		DWORD tid;
		bool waiting; // the innermost frame was outside the exe (Windows/driver code: sleeping or waiting)
		std::array<uint64_t, kFrames> rvas;
	};

	static void Run()
	{
		const uintptr_t base = (uintptr_t)GetModuleHandleW(nullptr);
		const auto* dos = (const IMAGE_DOS_HEADER*)base;
		const auto* nt = (const IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
		const uintptr_t end = base + nt->OptionalHeader.SizeOfImage;
		// Code sections only: a stack also holds pointers to the exe's global data, which are not return addresses.
		std::vector<std::pair<uintptr_t, uintptr_t>> code;
		const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
		for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++)
			if (sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)
				code.emplace_back(base + sec[i].VirtualAddress, base + sec[i].VirtualAddress + sec[i].Misc.VirtualSize);
		auto inCode = [&](uint64_t a) {
			for (auto& [lo, hi] : code)
				if (a >= lo && a < hi)
					return true;
			return false;
		};
		const DWORD self = GetCurrentThreadId();
		const DWORD pid = GetCurrentProcessId();

		std::map<std::tuple<DWORD, bool, std::array<uint64_t, kFrames>>, uint64_t> counts;
		std::map<DWORD, HANDLE> threads;
		std::vector<Sample> batch;
		batch.reserve(256);
		uint64_t rounds = 0;

		timeBeginPeriod(1);
		while (s_running)
		{
			// Refresh the thread list every 100 rounds (threads come and go during loads).
			if (rounds % 100 == 0)
			{
				HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
				THREADENTRY32 te{ sizeof(te) };
				if (snap != INVALID_HANDLE_VALUE && Thread32First(snap, &te))
				{
					do
					{
						if (te.th32OwnerProcessID == pid && te.th32ThreadID != self && !threads.count(te.th32ThreadID))
						{
							HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION,
								FALSE, te.th32ThreadID);
							if (h)
								threads[te.th32ThreadID] = h;
						}
					} while (Thread32Next(snap, &te));
				}
				if (snap != INVALID_HANDLE_VALUE)
					CloseHandle(snap);
			}

			batch.clear();
			for (auto& [tid, h] : threads)
			{
				if (batch.size() == batch.capacity())
					break;
				if (SuspendThread(h) == (DWORD)-1)
					continue;
				CONTEXT ctx{};
				ctx.ContextFlags = CONTEXT_FULL;
				Sample s{ tid, false, {} };
				if (GetThreadContext(h, &ctx))
				{
					// Walk the call chain with the unwind data Windows keeps for every module (the same information a
					// debugger uses for a backtrace). No allocation here: the thread may hold the heap lock.
					s.waiting = !inCode(ctx.Rip);
					int n = 0;
					for (int depth = 0; depth < 64 && n < kFrames && ctx.Rip != 0; depth++)
					{
						if (inCode(ctx.Rip))
							s.rvas[n++] = ctx.Rip - base;
						DWORD64 imageBase = 0;
						PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &imageBase, nullptr);
						if (fn == nullptr)
						{
							// Leaf function without unwind data: the return address is on top of the stack.
							MEMORY_BASIC_INFORMATION mbi;
							if (!VirtualQuery((void*)ctx.Rsp, &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT)
								break;
							ctx.Rip = *(const DWORD64*)ctx.Rsp;
							ctx.Rsp += 8;
							continue;
						}
						PVOID handlerData = nullptr;
						DWORD64 establisherFrame = 0;
						RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, ctx.Rip, fn, &ctx, &handlerData, &establisherFrame, nullptr);
					}
				}
				ResumeThread(h);
				batch.push_back(s);
			}
			for (const auto& s : batch)
				counts[{ s.tid, s.waiting, s.rvas }]++;
			rounds++;
			Sleep(1);
		}
		timeEndPeriod(1);

		for (auto& [tid, h] : threads)
			CloseHandle(h);

		const std::string name = fmt::format("profile_{}.txt", s_captureCount++);
		if (FILE* f = fopen(name.c_str(), "w"))
		{
			fprintf(f, "# rounds %llu (each samples every thread once); columns: thread kind count rva... (innermost first)\n", (unsigned long long)rounds);
			for (auto& [key, count] : counts)
			{
				fprintf(f, "%lu %s %llu", std::get<0>(key), std::get<1>(key) ? "wait" : "run", (unsigned long long)count);
				for (uint64_t rva : std::get<2>(key))
					if (rva)
						fprintf(f, " 0x%llX", (unsigned long long)rva);
				fprintf(f, "\n");
			}
			fclose(f);
		}
		LOGFN("[profiler] stopped after {} rounds, wrote {}", rounds, name);
	}

	// Called on the render thread when F10 goes down.
	void Toggle()
	{
		if (!s_running)
		{
			if (s_thread.joinable())
				s_thread.join();
			s_running = true;
			s_thread = std::thread(Run);
			LOGFN("[profiler] started (F10 again to stop)");
		}
		else
		{
			s_running = false; // the thread writes the file and exits; joined on the next start
		}
	}
}

// ---- Read call sites for the load profiler (heroes/load_profile.h) ----
// Every XReadFile records its host call stack (the recompiled sub_XXXXXX functions are real host frames; recompiled
// code doesn't store guest return addresses, so the guest stack can't be used). Every 5 s [loadprof] prints the top
// call stacks with their read count and the average time between reads on that stack: a path that reads exactly
// once per 16.7 ms is frame-locked. Symbolize the addresses with llvm-symbolizer (see tools/xbe_tools/profsym.py).
#include <chrono>
#include <mutex>
#include <heroes/load_profile.h>

namespace LoadProfile
{
	struct ReadSite
	{
		uint64_t count = 0, bytes = 0, lastNs = 0, gapNs = 0, gaps = 0;
		uint32_t thread = 0; // OS thread id of the last read (main game thread vs a loader thread)
	};
	static std::mutex s_siteMutex;
	static std::map<std::array<uint64_t, 20>, ReadSite> s_sites;

	void RecordReadSite(uint32_t length)
	{
		void* frames[20] = {};
		const USHORT n = RtlCaptureStackBackTrace(1, 20, frames, nullptr);
		const uintptr_t base = (uintptr_t)GetModuleHandleW(nullptr);
		std::array<uint64_t, 20> key{};
		for (USHORT i = 0; i < n && i < 20; i++)
			key[i] = (uintptr_t)frames[i] - base;

		const uint64_t now = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count();
		std::lock_guard l(s_siteMutex);
		ReadSite& site = s_sites[key];
		if (site.lastNs != 0)
		{
			site.gapNs += now - site.lastNs;
			site.gaps++;
		}
		site.lastNs = now;
		site.count++;
		site.bytes += length;
		site.thread = GetCurrentThreadId();
	}

	void ReportReadSites(double seconds)
	{
		std::lock_guard l(s_siteMutex);
		uint64_t total = 0;
		for (auto& [key, site] : s_sites)
			total += site.count;
		if (total >= 20)
		{
			std::vector<std::pair<const std::array<uint64_t, 20>*, const ReadSite*>> sorted;
			for (auto& [key, site] : s_sites)
				sorted.emplace_back(&key, &site);
			std::sort(sorted.begin(), sorted.end(), [](auto& a, auto& b) { return a.second->count > b.second->count; });
			// ReportReadSites runs on the presenting (main game) thread.
			LOGFN("[readsite] main (presenting) thread {}", GetCurrentThreadId());
			for (size_t i = 0; i < sorted.size() && i < 4; i++)
			{
				const ReadSite& site = *sorted[i].second;
				std::string stack;
				for (uint64_t rva : *sorted[i].first)
					if (rva)
						stack += fmt::format(" 0x{:X}", rva);
				LOGFN("[readsite] {} reads ({:.1f} KB avg) every {:.1f} ms on average, thread {}, stack{}", site.count,
					site.bytes / 1024.0 / site.count, site.gaps ? site.gapNs / 1e6 / site.gaps : 0.0, site.thread, stack);
			}
		}
		s_sites.clear();
	}
}
