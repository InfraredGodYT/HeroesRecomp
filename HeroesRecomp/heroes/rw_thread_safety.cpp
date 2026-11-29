// Heroes: RenderWare thread-safety fixes, ported from Shadow's patches/multi_core_patches.cpp.
//
// The original Xbox has one CPU core, so the game's threads never truly run at the same time. The recomp runs
// them in parallel on PC cores, so two threads (main loop + loading thread) can change RenderWare's frame
// "dirty list" at once and corrupt it, which eventually crashes. Shadow guards both functions that touch the
// list with one lock; Heroes uses the same RenderWare code (both functions match Shadow's exactly).
// Found by tools/xbe_tools/sdk_audit.py (PORT-MISSING), 2026-11-29.
//
// In plain terms: a critical section is a lock, like a mutex in other languages. Enter waits until no other
// thread holds it; Leave releases it. Only one thread at a time runs the code between the two.

#include <kernel/function.h>
#include <kernel/kernel.h>
#include <cpu/guest_thread.h>
#include <os/logger.h>

static XRTL_CRITICAL_SECTION g_rwDirtyListLock;

// Called once at startup from main.cpp (the stand-in in heroes/patch_stubs.cpp forwards here).
void HeroesInitRwLocks()
{
	RtlInitializeCriticalSection(&g_rwDirtyListLock);
}

// @address 0x2A5120
// @original sub_2A5120 (RwFrameUpdateObjects; Shadow sub_2E1300, exact match)
// @status equivalent (original runs unchanged, only wrapped in the lock when it touches the dirty list)
// @tested builds only
X86_FUNC_IMPL(__imp__sub_2A5120);
X86_OVERRIDE_FUNC(sub_2A5120)
{
	auto frame = X86_LOAD_U32(ctx.esp.u32 + 4);
	bool locked = false;
	if (frame)
	{
		auto frameRoot = X86_LOAD_U32(frame + 0xa0);
		auto flag = (uint32_t)X86_LOAD_U8(frameRoot + 0x3);
		if ((flag & 3) == 0) // the dirty list is only updated when this condition passes
		{
			RtlEnterCriticalSection(ctx, &g_rwDirtyListLock);
			locked = true;
		}
	}

	__imp__sub_2A5120(ctx, base);

	if (locked)
		RtlLeaveCriticalSection(&g_rwDirtyListLock);
}

// @address 0x2B3DB0
// @original sub_2B3DB0 (RwFrameSyncDirty; Shadow sub_2EC720, exact match)
// @status equivalent (original runs unchanged inside the lock)
// @tested builds only
X86_FUNC_IMPL(__imp__sub_2B3DB0);
X86_OVERRIDE_FUNC(sub_2B3DB0)
{
	RtlEnterCriticalSection(ctx, &g_rwDirtyListLock);
	__imp__sub_2B3DB0(ctx, base);
	RtlLeaveCriticalSection(&g_rwDirtyListLock);
}

// ---- More of Shadow's multi-core fixes for shared code (sdk_audit.py / patch review, 2026-11-29) ----------------

static XRTL_CRITICAL_SECTION g_fmvLock;        // CRI Sofdec movie player
static XRTL_CRITICAL_SECTION g_rwCameraLock;   // RenderWare current camera
static XRTL_CRITICAL_SECTION g_rwWorldLock;    // RenderWare current world

void HeroesInitMoreLocks()
{
	RtlInitializeCriticalSection(&g_fmvLock);
	RtlInitializeCriticalSection(&g_rwCameraLock);
	RtlInitializeCriticalSection(&g_rwWorldLock);
}

// Movie playback (Sofdec): lock, and skip a call with a null handle (crash when skipping movies in Shadow).
// @address 0x305980
// @original sub_305980 (Shadow sub_34AB40, exact match)
// @status equivalent + null check (as ShadowRecomp)
// @tested builds only
X86_FUNC_IMPL(__imp__sub_305980);
X86_OVERRIDE_FUNC(sub_305980)
{
	RtlEnterCriticalSection(ctx, &g_fmvLock);
	if (!X86_LOAD_U32(ctx.esp.u32 + 4))
	{
		ctx.esp.u32 += 4; // pop the return address: return without running the original
		RtlLeaveCriticalSection(&g_fmvLock);
		return;
	}
	__imp__sub_305980(ctx, base);
	RtlLeaveCriticalSection(&g_fmvLock);
}

// @address 0x305630
// @original sub_305630 (MWSFSVR_IsMwsstStatError; Shadow sub_34C140, exact match)
// @status equivalent + null check (as ShadowRecomp)
// @tested builds only
X86_FUNC_IMPL(__imp__sub_305630);
X86_OVERRIDE_FUNC(sub_305630)
{
	RtlEnterCriticalSection(ctx, &g_fmvLock);
	if (!X86_LOAD_U32(ctx.esp.u32 + 4))
	{
		ctx.esp.u32 += 4;
		RtlLeaveCriticalSection(&g_fmvLock);
		return;
	}
	__imp__sub_305630(ctx, base);
	RtlLeaveCriticalSection(&g_fmvLock);
}

// RenderWare camera: the lock is held from BeginUpdate until EndUpdate (EndUpdate isn't called if Begin fails).
// @address 0x2A4960
// @original sub_2A4960 (RwCameraBeginUpdate; Shadow sub_2DCDE0, unique byte-pattern match)
// @status equivalent (wrapped in a lock)
// @tested builds only
X86_FUNC_IMPL(__imp__sub_2A4960);
X86_OVERRIDE_FUNC(sub_2A4960)
{
	RtlEnterCriticalSection(ctx, &g_rwCameraLock);
	__imp__sub_2A4960(ctx, base);
	if (!ctx.eax.u32)
		RtlLeaveCriticalSection(&g_rwCameraLock);
}

// @address 0x2A4930
// @original sub_2A4930 (RwCameraEndUpdate; Shadow sub_2DCDB0, unique byte-pattern match)
// @status equivalent (wrapped in a lock)
// @tested builds only
X86_FUNC_IMPL(__imp__sub_2A4930);
X86_OVERRIDE_FUNC(sub_2A4930)
{
	__imp__sub_2A4930(ctx, base);
	RtlLeaveCriticalSection(&g_rwCameraLock);
}

// RenderWare world camera: same pattern.
// @address 0x283E00
// @original sub_283E00 (WorldCameraBeginUpdate; Shadow sub_2CBA40, exact match)
// @status equivalent (wrapped in a lock)
// @tested builds only
X86_FUNC_IMPL(__imp__sub_283E00);
X86_OVERRIDE_FUNC(sub_283E00)
{
	RtlEnterCriticalSection(ctx, &g_rwWorldLock);
	__imp__sub_283E00(ctx, base);
	if (!ctx.eax.u32)
		RtlLeaveCriticalSection(&g_rwWorldLock);
}

// @address 0x283E30
// @original sub_283E30 (WorldCameraEndUpdate; Shadow sub_2CBA70, exact match)
// @status equivalent (wrapped in a lock)
// @tested builds only
X86_FUNC_IMPL(__imp__sub_283E30);
X86_OVERRIDE_FUNC(sub_283E30)
{
	__imp__sub_283E30(ctx, base);
	RtlLeaveCriticalSection(&g_rwWorldLock);
}

// Bail out if RenderWare's current world is null (another thread may have cleared it).
// The function is a jump tail, so returning needs no stack adjustment.
// @address 0x287610
// @original sub_287610 (Shadow sub_2D4A90, exact match; reads the RW current-world global, Heroes 0x6337A4)
// @status equivalent + null check (as ShadowRecomp)
// @tested builds only
X86_FUNC_IMPL(__imp__sub_287610);
X86_OVERRIDE_FUNC(sub_287610)
{
	if (!X86_LOAD_U32(0x6337A4))
	{
		ctx.eax.u32 = 0;
		return;
	}
	__imp__sub_287610(ctx, base);
}
