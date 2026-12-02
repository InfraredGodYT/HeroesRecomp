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
	// Frame pacing (2026-12-02: loads 3.2-3.7x slower than xemu; is the load loop running at 60 fps?)
	inline std::atomic<uint64_t> frames{0}, presentNs{0}, paceNs{0};   // D3DDevice_Swap: count, Video::Present, 60 Hz pacer
	inline std::atomic<uint64_t> immediateFrames{0};                   // of those, presented without waiting for vblank
	inline std::atomic<uint64_t> vblankWaits{0}, vblankNs{0};          // CRI_BlockUntilVerticalBlank, all threads

	// Read call sites (2026-12-02): which code issues the file reads during a load, how often, and how far apart.
	// Implemented in heroes/sampling_profiler.cpp (needs Windows headers). RecordReadSite is called by XReadFile.
	void RecordReadSite(uint32_t length);
	void ReportReadSites(double seconds);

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
		const uint64_t f = frames.exchange(0), pns = presentNs.exchange(0), pace = paceNs.exchange(0);
		const uint64_t imm = immediateFrames.exchange(0);
		const uint64_t vw = vblankWaits.exchange(0), vns = vblankNs.exchange(0);
		if (reads == 0 && uploads == 0)
		{
			ReportReadSites(seconds);
			return;
		}
		LOGFN("[loadprof] {:.1f} s: file reads {} ({:.1f} MB, {:.0f} ms) | texture uploads {} ({:.0f} ms) | {:.1f} fps, "
			"{} immediate, present {:.0f} ms, pacer {:.0f} ms | vblank waits {} ({:.0f} ms)", seconds, reads, bytes / 1048576.0,
			fns / 1e6, uploads, tns / 1e6, f / seconds, imm, pns / 1e6, pace / 1e6, vw, vns / 1e6);
		ReportReadSites(seconds); // prints only when a window had many reads; always resets
	}
}
