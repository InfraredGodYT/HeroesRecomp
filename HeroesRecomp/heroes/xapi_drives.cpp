// Heroes: XAPI drive mounting, ported from Shadow's patches/start_patches.cpp.
//
// On a real Xbox these mount the utility (cache) partition and map drive letters by creating kernel devices
// (IoCreateDevice). The host's file system serves the game's drives itself, so ShadowRecomp makes them report
// success without touching any device. Heroes ran the original code instead (the IoCreateDevice stub showed up
// in the first log). Found by tools/xbe_tools/sdk_audit.py, 2026-11-29.
// Shadow's 4th drive hook (sub_2B0164, T:/U: mapping via "t:\$u\") has no counterpart in Heroes' XDK 5659.

#include <kernel/function.h>

static constexpr uint32_t STATUS_SUCCESS_ = 0;

// @address 0x27ACCC
// @original sub_27ACCC (TryOpenVolume; Shadow sub_2B0CE1, exact match)
// @status stub (always succeeds, as in ShadowRecomp)
// @tested builds only
uint32_t Heroes_TryOpenVolume(uint32_t /*fileHandle*/)
{
	return STATUS_SUCCESS_;
}

// @address 0x27A992
// @original sub_27A992 (MapLetterToDirectory; Shadow sub_2B0C27, same decompiled body)
// @status stub (always succeeds, as in ShadowRecomp)
// @tested builds only
uint32_t Heroes_MapLetterToDirectory(uint32_t /*fileHandle*/, uint32_t /*letter*/)
{
	return STATUS_SUCCESS_;
}

// @address 0x2794E0
// @original sub_2794E0 (XMountUtilityDrive; Shadow sub_2AF4B3, same decompiled body and locals)
// @status stub (returns TRUE, as in ShadowRecomp)
// @tested builds only
uint32_t Heroes_XMountUtilityDrive(uint32_t /*formatClusterSize*/)
{
	return 1;
}

GUEST_FUNCTION_HOOK_STDCALL(sub_27ACCC, Heroes_TryOpenVolume);
GUEST_FUNCTION_HOOK_STDCALL(sub_27A992, Heroes_MapLetterToDirectory);
GUEST_FUNCTION_HOOK_STDCALL(sub_2794E0, Heroes_XMountUtilityDrive);
