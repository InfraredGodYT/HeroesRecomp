// Heroes controller plumbing (2026-11-30: no input at all).
//
// Heroes reads pads the standard XDK way, every frame (sub_693F0):
//   XGetDeviceChanges(XDEVICE_TYPE_GAMEPAD, &inserted, &removed)
//   for each newly inserted port: handle = XInputOpen(type, port, 0, 0); XInputGetCapabilities(handle, &caps)
//   XInputGetState(handle, &state)          <- hooked by the host (input/input.cpp, input::GetState)
// The host's GetState expects handle = port + 1 (1..4); Shadow gets that by replacing its own game function that
// stores handles (Shadow sub_2AAC20). Heroes has no such function, so the XInput library itself is replaced here.
// Without this, the real XGetDeviceChanges (no USB emulation) never reported a pad, the game never opened one, and
// no input reached it.
//
// Calling conventions are from the originals' `ret N` (checked by tools/xbe_tools/hook_abi_audit.py).
//
// C++ notes: `static` on a variable inside a function keeps its value between calls (like a module-level local in
// Lua); `extern` declares a function defined in another file (input/input.cpp) so this file can call it.

#include <kernel/function.h>
#include <kernel/memory.h>
#include <os/logger.h>
#include <atomic>
#include <cstring>

HANDLE XInputOpen(int* a1, int a2); // input/input.cpp: binds the host's SDL controllers (posted to the main thread)

static constexpr uint32_t kAllPorts = 0xF; // ports 0-3, like Shadow's handle table (i + 1 for every port)

// @address 0x380194
// @original sub_380194 (XGetDeviceChanges(DeviceType, *pInsertions, *pRemovals), ret 0xC)
// @status stub: reports all 4 ports inserted once, never removed
// @tested boot only
static uint32_t Heroes_XGetDeviceChanges(uint32_t deviceType, uint32_t* pInsertions, uint32_t* pRemovals)
{
	static std::atomic<bool> s_reported{false};
	const bool first = !s_reported.exchange(true);
	if (pInsertions) *pInsertions = first ? kAllPorts : 0;
	if (pRemovals) *pRemovals = 0;
	return first ? 1 : 0; // TRUE when something changed
}

// @address 0x380172
// @original sub_380172 (XGetDevices(DeviceType), ret 4)
// @status stub
// @tested boot only
static uint32_t Heroes_XGetDevices(uint32_t deviceType)
{
	return kAllPorts;
}

// @address 0x37FE6B
// @original sub_37FE6B (XInputOpen(DeviceType, dwPort, dwSlot, pPollingParameters), ret 0x10)
// @status stub: handle = port + 1, the convention of the host's GetState/SetState
// @tested boot only
static uint32_t Heroes_XInputOpen(uint32_t deviceType, uint32_t port, uint32_t slot, uint32_t pollingParameters)
{
	static std::atomic<bool> s_bound{false};
	if (!s_bound.exchange(true))
	{
		XInputOpen(nullptr, 0); // bind host controllers once
		LOGFN("Heroes XInput: opened port {} (handle {})", port, port + 1);
	}
	return port + 1;
}

// @address 0x37FEC1
// @original sub_37FEC1 (XInputClose(hDevice), ret 4)
// @status stub
// @tested boot only
static void Heroes_XInputClose(uint32_t handle)
{
}

// @address 0x37FECD
// @original sub_37FECD (XInputGetCapabilities(hDevice, pCapabilities), ret 8)
// @status stub: a standard gamepad
// @tested boot only
static uint32_t Heroes_XInputGetCapabilities(uint32_t handle, uint8_t* pCapabilities)
{
	if (pCapabilities)
	{
		// XINPUT_CAPABILITIES: BYTE SubType, BYTE Reserved, XINPUT_GAMEPAD In (18 bytes), XINPUT_RUMBLE Out (4 bytes)
		std::memset(pCapabilities, 0, 24);
		pCapabilities[0] = 1; // XINPUT_DEVSUBTYPE_GC_GAMEPAD
	}
	return 0; // ERROR_SUCCESS
}

GUEST_FUNCTION_HOOK_STDCALL(sub_380194, Heroes_XGetDeviceChanges);
GUEST_FUNCTION_HOOK_STDCALL(sub_380172, Heroes_XGetDevices);
GUEST_FUNCTION_HOOK_STDCALL(sub_37FE6B, Heroes_XInputOpen);
GUEST_FUNCTION_HOOK_STDCALL(sub_37FEC1, Heroes_XInputClose);
GUEST_FUNCTION_HOOK_STDCALL(sub_37FECD, Heroes_XInputGetCapabilities);
