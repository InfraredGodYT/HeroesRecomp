#pragma once
// Heroes load profiler (2026-12-01: Story Select and stage loads take longer than on Dolphin).
// Counts the time spent in the host work that loading triggers: file reads (XReadFile) and texture conversion +
// upload (CopyTextureToGPU, which waits for the GPU once per texture). Report() runs once per presented frame and
// prints a line every 5 seconds in which anything was counted:
//   [loadprof] 5.0 s: file reads N (X MB, Y ms) | texture uploads N (Z ms)
// If those totals are small compared with a load's length, the time goes to the game's own (recompiled) code.
//
// C++ notes: `inline` variables in a header exist once for the whole program (like one shared module table);
// std::atomic makes the counters safe to update from several threads (loader thread, render thread).
// ScopeTimer adds the time between its creation and the end of the enclosing `{ }` block (RAII: the destructor runs
// automatically there, a bit like Python's `with`).

#include <atomic>
#include <chrono>
#include <cstdint>
#include <os/logger.h>

namespace LoadProfile
{
	inline std::atomic<uint64_t> fileReads{0}, fileBytes{0}, fileNs{0};
	inline std::atomic<uint64_t> texUploads{0}, texNs{0};

	struct ScopeTimer
	{
		std::atomic<uint64_t>& total;
		std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
		explicit ScopeTimer(std::atomic<uint64_t>& t) : total(t) {}
		~ScopeTimer()
		{
			total += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
		}
	};

	// Game thread, once per Present.
	inline void Report()
	{
		using clock = std::chrono::steady_clock;
		static clock::time_point s_last = clock::now();
		const auto now = clock::now();
		const double seconds = std::chrono::duration<double>(now - s_last).count();
		if (seconds < 5.0)
			return;
		s_last = now;

		const uint64_t reads = fileReads.exchange(0), bytes = fileBytes.exchange(0), fns = fileNs.exchange(0);
		const uint64_t uploads = texUploads.exchange(0), tns = texNs.exchange(0);
		if (reads == 0 && uploads == 0)
			return;
		LOGFN("[loadprof] {:.1f} s: file reads {} ({:.1f} MB, {:.0f} ms) | texture uploads {} ({:.0f} ms)", seconds, reads,
			bytes / 1048576.0, fns / 1e6, uploads, tns / 1e6);
	}
}
