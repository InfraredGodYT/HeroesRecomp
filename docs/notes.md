# Research notes

Discoveries, dead ends and open questions. Newest sections at the bottom.

## 2026-11-26: Heroes `default.xbe` facts

Source: Sonic Heroes NTSC-U Xbox ISO (plain XISO, XDVDFS header at 0x10000, no video partition).
Regenerate with `tools/xbe_tools/xbe_info.py`.

### Identity
| Field | Value |
|---|---|
| File size | 5,525,504 bytes |
| SHA-1 | `32c9fe34c5db74b1f5f4890388a4e9b84f6f0ae7` |
| Title | `SONICHEROES` |
| Title ID | `0x5345002B` (`SE-043`: SEGA) |
| Region | `0x1` (North America) |
| Version | 1 |
| Kind | retail (entry/thunk XOR keys) |

### Layout
| Field | Value |
|---|---|
| Base address | `0x10000` |
| Entry point | `0x27972B` |
| Kernel thunk table | `0x386620` (start of `.rdata`) |
| Image size | `0x742FA0` (~7.3 MB) |
| Stack commit | `0x40000` |
| Heap reserve | `0x100000` |
| Init flags | `0x5` |

Sections: guest virtual address, virtual size, file offset, size in the file, flags:
```
.text      va 0x00011000  vsize 0x00319E8C  raw 0x00001000  rsize 0x00319E8C  flags 0x16
D3D        va 0x0032AEA0  vsize 0x00013588  raw 0x0031B000  rsize 0x0000FCC0  flags 0x7
DSOUND     va 0x0033E440  vsize 0x0001C614  raw 0x0032B000  rsize 0x0001C3AC  flags 0x7
PSFD00     va 0x0035AA60  vsize 0x00001758  raw 0x00348000  rsize 0x00001758  flags 0x26
PSFD_I     va 0x0035C1C0  vsize 0x000003C8  raw 0x0034A000  rsize 0x000003C8  flags 0x36
PSFD_B     va 0x0035C5A0  vsize 0x00000898  raw 0x0034B000  rsize 0x00000898  flags 0x36
PSFD_P     va 0x0035CE40  vsize 0x00000610  raw 0x0034C000  rsize 0x00000610  flags 0x16
DOLPHIN    va 0x0035D460  vsize 0x00000024  raw 0x0034D000  rsize 0x00000024  flags 0x6
D3DX       va 0x0035D4A0  vsize 0x00000470  raw 0x0034E000  rsize 0x00000470  flags 0x7
XGRPH      va 0x0035D920  vsize 0x00021358  raw 0x0034F000  rsize 0x000206DC  flags 0x7
XPP        va 0x0037EC80  vsize 0x0000799C  raw 0x00370000  rsize 0x0000799C  flags 0x7
.rdata     va 0x00386620  vsize 0x00055FDC  raw 0x00378000  rsize 0x00055FCC  flags 0x6
.data      va 0x003DC600  vsize 0x0036BA4C  raw 0x003CE000  rsize 0x00168D14  flags 0x7
DOLBY      va 0x00748060  vsize 0x00007180  raw 0x00537000  rsize 0x0000716C  flags 0x26
$$XTINFO   va 0x0074F1E0  vsize 0x00000084  raw 0x0053F000  rsize 0x00000084  flags 0x38
$$XTIMAGE  va 0x0074F280  vsize 0x00002800  raw 0x00540000  rsize 0x00002800  flags 0x38
$$XSIMAGE  va 0x00751A80  vsize 0x00001000  raw 0x00543000  rsize 0x00001000  flags 0x38
.XTLID     va 0x00752A80  vsize 0x00000510  raw 0x00544000  rsize 0x00000510  flags 0x38
```
Observations (unverified guesses are marked "?"):
- **Code is in `.text`.** Guest addresses in Ghidra/IDA and in `recompConfig.toml` start at 0x11000. File offset = address − 0x10000 within `.text`.
- **`D3D`, `DSOUND`, `D3DX`, `XGRPH` and `XPP`** are XDK library code linked in. The recompiler translates them too, so the host emulates the hardware they talk to (NV2A, APU) rather than the D3D8 API.
- **`DOLBY`** (flags 0x26) is probably the Dolby Digital encoder image for the audio DSP?
- **`PSFD*` are probably the "PSF" (pixel shader / fixed-function?) data?** Unknown, check before relying on it.
- **`DOLPHIN`** (0x24 bytes): an unknown name. Possibly a GameCube-port leftover (Dolphin is the GameCube codename)?
- **`.data`** has 0x36BA4C of virtual size but only 0x168D14 stored in the file. The rest is zero-filled at load (BSS).

### XDK libraries
Every library is from **XDK build 5659**:
```
XAPILIB   1.0.5659  qfe 1     D3D8      1.0.5659  qfe 4     DSOUND    1.0.5659  qfe 1
XBOXKRNL  1.0.5659  qfe 1     LIBCMT    1.0.5659  qfe 1     D3DX8     1.0.5659  qfe 1
XGRAPHC   1.0.5659  qfe 1
```
- XboxRecomp2 writes the D3D8 build into `x86_config.h` as `X86_CODE_D3D8V`. `HeroesRecomp/gpu/renderstate.cpp` (a CXBX-Reloaded table) uses it to pick the render-state layout. 5659 is a well-known build in CXBX's tables, so the layout should be right, but verify it once rendering starts.
- **Shadow uses XDK 5849** (see the comparison below), so the SDK code differs between the two games.

### Kernel imports
Heroes imports **116** kernel exports. It has no non-kernel import directory.
- **94** are already implemented in the host: `GUEST_FUNCTION_HOOK*(__imp__Name, ...)` in `HeroesRecomp/kernel/imports.cpp` and others. The host implements 98 in total.
- **22** are not. XboxRecomp2 (`xbe/kernel/mod.rs`) classes them as:
  - **14 data exports** (variables, keys and objects, not functions): `ExEventObjectType`, `HalBootSMCVideoMode`, `HalDiskCachePartitionCount`, `IdexChannelObject`, `KeTickCount`, `LaunchDataPage`, `PsThreadObjectType`, `XboxAlternateSignatureKeys`, `XboxHDKey`, `XboxHardwareInfo`, `XboxKrnlVersion`, `XboxSignatureKey`, `XeImageFileName`, `XePublicKeyData`.
    - Shadow imports most of these too, and they aren't `GUEST_FUNCTION_*` registrations, so XboxRecomp2/the host handle data exports some other way. Confirm for the ones only Heroes uses.
  - **8 functions:** `HalIsResetOrShutdownPending`, `IoCreateDevice`, `IoInvalidDeviceRequest`, `IoMarkIrpMustComplete`, `IoStartNextPacket`, `IoStartPacket`, `IofCompleteRequest`, `XcVerifyPKCS1Signature`.
    - The `Io*` set is the device-driver API, probably used by XAPI's statically linked memory unit/USB driver. `XcVerifyPKCS1Signature` is probably for save-signature checks? Find out which are actually called at runtime before implementing them; stub them so they log once.

## 2026-11-26: First XboxRecomp2 run

Config: `HeroesRecompLib/private/heroes_min.toml`. It has Shadow's generic `[optimizations]`, `[speed_hacks] enable = false`, and an empty `[fixes]`.
- **First run: a panic in `eliminate_stack_args`.**
  - It moves stack arguments into registers. Heroes passes `-1` (`push 0xFFFFFFFF`), and `decode/encode.rs` handed it to Zydis as an unsigned 64-bit value (`u64::from`).
  - Zydis rejected that as an imm32.
  - **Fixed** in our XboxRecomp2 fork (`heroes` branch, `0de40bf`) by sign-extending. Shadow never hit this case.
- **After the fix:** the run takes about 8 s.
  - 20,201 functions: 2,417 from known entry points + 17,784 "fallback" (brute-force) functions
  - 875 switch tables
  - 79 C++ units
  - about 3,600 unresolved calls/jumps
  - a few `DecodeFailed`/`OverlappingInstruction` stops, where data was read as code
- **Next:** only 2,417 functions were reached from known entry points. Most Heroes code is reached through function pointers (vtables, object tables), so discovery leans on brute force. Shadow's config has many `[fixes] functions` entries for the same reason. A missing function shows up at runtime as `UNKNOWN FUNCTION REACHED`.

## 2026-11-27: How ShadowRecomp's host depends on Shadow's binary

The "generic" host is not generic. It hooks **Shadow's** XDK and engine functions by address:
- `sub_3E5A27` = `DirectSoundCreate` in Shadow's XBE
- `sub_3DDAB0` = D3D `CreateDevice`
- file I/O, heap, textures, vertex buffers, shaders and so on

Everything goes through `X86_OVERRIDE_FUNC(sub_X)`, `GUEST_FUNCTION_HOOK*(sub_X, ...)` and `[[midasm_hook]]` entries.

### Reference binary
Shadow's `default.xbe`, from the owner's Xbox ISO, is in `HeroesRecompLib/private/shadow_default.xbe` (gitignored).
- 5,447,680 bytes, SHA-1 `7e63ee47ec4e37c3104d4f5fec9bde37e9cf1aa3`
- Title ID `0x53450086`, version 9
- This is the build ShadowRecomp targets: `0x3E5A27`, `0x3E419C` and `0x3DDAB0` are each the exact start of a function. The byte before is a `ret`/padding, and the function opens with `push ebp; mov ebp, esp`.
- **XDK 5849** (D3D8 qfe 15, DSOUND qfe 11), vs. Heroes' 5659. SDK functions changed between the two builds, so matching Shadow → Heroes must allow small differences, and some functions will need manual checks.

### What depends on Shadow addresses
| Where | Count | What | Plan |
|---|---|---|---|
| `patches/*.cpp` | 470 overrides + 378 of 387 midasm hooks | Shadow gameplay fixes and features | **Excluded from the build** (2026-11-27). Kept as reference. |
| core host: `gpu/` (~70), `audio/audio.cpp` (32), `misc_impl.cpp` (22), `kernel/io/file_system.cpp` (16), `mod/mod_loader.cpp` (12), `kernel/heap.cpp` (8), `os/gamelogs.cpp` (8), `app.cpp` (6), `input/` (3), ... | about 210 | XDK replacements (DirectSound, D3D, file I/O, heap) and engine glue | Must be **re-pointed at Heroes' addresses**. Next: a Shadow → Heroes function-matching tool. |
| Shadow-only features: achievements, Discord RPC (`misc/rich_presence/shadow/`), multiplayer HUD | | read Shadow game state | Disable. |

### Safety: what fails loudly and what doesn't
- **Loud (safe):** `X86_OVERRIDE_FUNC(sub_X)` has a `static_assert` requiring `sub_X` in `[fixes].function_hooks`. With Heroes' empty list, every leftover Shadow override is a compile error. Calls to Shadow addresses that don't exist in Heroes are link errors (169 of 175 referenced addresses).
- **Silent (dangerous):** these compile fine and would corrupt or misread Heroes at runtime. Every one must be guarded or ported before the game runs:
  - **Direct call that lands on a real Heroes function:** `exports.cpp:46` calls `sub_25BF80`, Shadow's "play sound effect" (thiscall on `IsndSeInstance`). Heroes has an unrelated function at `0x25BF80`.
    - The other 5 address collisions (`sub_11430`, `sub_1B2C30`, `sub_1F360`, `sub_25CBB0`, `sub_2AAC20`) are overrides, so the `static_assert` catches them.
  - **Fixed guest memory addresses.** All of them fall inside Heroes' `.data` (`0x3DC600`–`0x748060`).
    - **Writes:**
      - `app.cpp`: frame time `0x541FA8`, written **every frame**; voice language `0x54DD8C`
      - `audio/audio.cpp`: `0x54DD8C`, `0x51DD80`, plus calls to `sub_328BB0`
      - `user/config.cpp`: `0x54DD88`, `0x541504`
      - `input/input.cpp`: controller ports `0x559984 + 4*i`
    - **Reads:**
      - `app.cpp`: game mode `0x5022A4`
      - `gpu/pushbuffer.cpp`: a color at `0x55B3C0..CC`
      - `gpu/vertexbuffer.cpp`: `0x55F8F0`
      - `mod/mod_loader.cpp`: `0x54DD8C`
      - `ui/options_menu.cpp` and `ui/multiplayer_hud.cpp`: HUD state `0x54DE78` and more
      - `user/achievement_manager.cpp`
      - `misc/rich_presence/shadow/shadow.cpp`
  - Find these again with:
    `git grep -n -E 'X86_(LOAD|STORE)_[A-Z0-9]+\(0x|GuestVariable|GuestToHostFunction<.*sub_' -- HeroesRecomp ':!HeroesRecomp/patches'`

## 2026-11-27: Matching Shadow functions to Heroes

Tool: `tools/xbe_tools/match_shadow.py` writes `docs/shadow-matches.md`. It has no disassembler and uses no new dependency. It masks call/jump distances and in-image addresses, then compares bytes.
- **2,547 functions** are identical and unique in both games. Call-target matching adds 141 tiny wrappers, for 2,688 matched pairs in total.
- **Result:** 94 of the host's ~200 Shadow function bindings have a HIGH-confidence Heroes address.
  - All of them land in the same-named section, a check the tool doesn't use.
  - The DSOUND wrappers keep identical spacing.
- **D3D library layout:** Heroes = Shadow − about `0xA4D70`, with small drift where functions changed size between XDK 5849 and 5659. The tool's "layout" evidence uses this.
- **What doesn't match automatically:**
  - XAPI/CRT internals that changed between XDK builds (heap, `XInputOpen`)
  - Shadow's own game code and data, which has no copy in Heroes
  - mid-function hooks inside functions that changed
- `IDirectSoundBuffer_SetMixBinVolumes` has no slot in Heroes' DSOUND layout (`SetHeadroom` → `Play` is 0x1C apart in Heroes, but 0x38 in Shadow with it in between). Heroes' 5659 DSOUND probably doesn't link it.

## 2026-11-28: Installer branding

The installer used Shadow Recompiled's own branding: an edited official Shadow render as the background, the FoxWorkshop logo and name, and a commissioned fan cover of "Broken" by Kondrashov's Lair (not the original song). It now uses our fork of the resources repo, `InfraredGodYT/HeroesRecompResources` (submodule path still `ShadowRecompResources/`, branch `heroes`).

**Policy, following Shadow Recompiled's precedent (owner's decision, 2026-11-28):**
- **Official game art, edited or as-is, may go in the public resources** (as Shadow Recompiled does).
- **Original game music does not.** It stays local-only; only covers or original tracks may be public.

**What it uses now:**
- **Public:**
  - the owner's Sonic Heroes wallpaper (background)
  - the Team Sonic emblem (logo next to "Heroes Recompiled" and the icon)
  - fitted by `tools/branding/make_branding.ps1`
- **No installer music in public builds.** Shadow's `installer.ogg` and `installer.wav` were removed. `HEROES_RECOMP_INSTALLER_MUSIC` is only defined when a track exists.
- **Success screen:** says "Heroes Recompiled". The credits list the port's author, then the Shadow Recompiled team.

**Local overrides for the owner's own builds:**
- Put files in `ShadowRecompResources/local/` (gitignored in the fork) at the same relative path. `BIN2C` in `HeroesRecomp/CMakeLists.txt` then embeds them instead (configure prints "Local resource override: ..."), and the Win32 `.ico` is taken from there too.
- In use now: `local/music/installer.ogg` = "What I'm Made Of (Instrumental)", converted from MP3 with ffmpeg (SDL_mixer is built without MP3). Never commit it.

**Still Shadow Recompiled's** (their repo has no license file, so all rights reserved by default; replace with Heroes equivalents before any public release):
- options-menu backgrounds (`images/common/Options*.png`, `TitleBg.png`)
- menu sounds (`sounds/sys_menu_*.ogg`)
- font atlas, button images, achievement and multiplayer-HUD art
- the animated fire and line effects drawn over the installer background (`DrawAnimatedFire`/`DrawLoopLines` in `installer_wizard.cpp`, code, Shadow-themed)

## 2026-11-28: Second crash (TLS) and hidden Shadow constants

- **Crash 2:** a null write to guest `0xC` in `sub_27F12B`, which is the C runtime's per-thread setup, called from the initializer table walker `sub_27B343`.
  - **Cause:** `cpu/guest_thread.cpp` stored the thread's TLS pointer using Shadow's hardcoded `_tls_index` address (`0x5599A8`).
  - **Fix:** read it from the XBE's TLS directory (`m_TLS->dwTLSIndexAddr`; Heroes `0x611654`), so it's correct for any XBE.
- **Hidden constants:** that address was invisible to `shadow_bindings.py`, because it was a named constant. The scanner now also reports **any hex literal inside Shadow's image range** (kind `const`), and `match_shadow.py` matches them. 30 found:
  - **Matched by cross-references:**
    - D3D device pointer `0x3E0A18`→`0x33BC38` (83/83)
    - device memory `0x3E0A20`→`0x33BC40`
    - render-state table `0x3E0780`→`0x33B9A0`
    - deferred texture state `0x3E0580`→`0x33B7A0`
    - RW D3D8 raster ext offset `0x57DD20`→`0x632898`
    - CRI TObjBGM `0x5502EC`→`0x548714`
  - **Verified in Ghidra:** the OHCI USB interrupt handler the host must not call, Shadow `0x4286AD` → Heroes `0x3851C0` (identical body).
  - **Disabled until found:**
    - `padstate.h` `GetControllerSlot` (Shadow ControllerManager `0x541A68`) returns `nullptr`
    - the voice lookup on TObjSERIF (`0x5502FC`; candidate `0x548724`, 1/1)
    - the mod loader's spin-trail colour writes (`0x449D60`)
  - **Unused or harmless:**
    - `PresentMemAddr`, `AutoDepthStencilFormat`, `g_cameraAddr`, `ppDSEventAddr` and `FindBonSlot` (`util.h`, uncalled)
    - `dword_55FDEC` (only in the unregistered `_XbSubmitNode` midasm hook)
    - the thread-name `case` labels
    - `ADXM_VSYNC_THREAD`/`ADXM_FS_THREAD` (`video.cpp`): they only matter above 60 FPS (Phase 4)
- **Installer:**
  - **Background:** the owner's square Sonic Heroes artwork (free to use, no credit required). It's drawn keeping its proportions ("cover": fill the window, trim the overflow) instead of stretched, with no 32 px crop.
  - **Effects:** Shadow's animated fire and loop lines are no longer drawn; their functions are left in place, unused.

## 2026-11-28: Third crash, functions missing from discovery

- **Crash 3:** a jump to host address 0. The C runtime init `sub_27B2EB` calls the pointer at `.data:0x53A768`, which is `0x27C0EF` (the CRT floating-point init hook). XboxRecomp2 had no function there, so the lookup returned null.
- **General fix: compare with Ghidra.**
  - `tools/ghidra_scripts/ListFunctions.java` exports Ghidra's 20,272 functions with sizes.
  - Of the 83 that XboxRecomp2 lacks, **28 are pointed to from data sections**: the CRT init hooks plus a block at `0x370E0C`–`0x373838` reached through function-pointer tables at `0x544180`–`0x544400` (likely the CRT math dispatch).
  - All 28 are now in `[fixes] functions` with Ghidra's sizes. Discovery from known entry points went 2,417 → 2,490.
  - Note: XBE `.data` has the executable flag (`0x7`), so "skip executable sections" is the wrong filter. Filter by section name.
- **Branding:**
  - The installer background is now Reckoman12's 4K artwork (3840×2160), credited in the README and the installer credits.
  - The menu confirm sound (`sounds/sys_menu_ok.ogg`, Shadow's gunshot) is now Heroes' menu-select sound (owner's file, converted with ffmpeg).
  - Game sound effects follow the art policy: public is OK, like Shadow Recompiled's. Only music stays local.
  - The cursor, cancel and invalid sounds are still Shadow's.

## 2026-11-28: Fourth crash, XPP driver table

- **Crash 4:** the game got past the CRT into its own code: `sub_2796B7` → `sub_69A00` → `sub_67970` → … → `sub_37F584`. That last one made an indirect call to `0x37EE3C`, which was missing.
- **Cause:** the XPP section (USB/controller driver) has a dispatch table **embedded in code** at `0x37ECC4`–`0x37EE30`. XboxRecomp2 stopped decoding there ("0x37EC80: stopped at 0x37ECC3") and never followed the pointers.
- **Fix:** the 6 targets are added to `[fixes] functions`: `0x37EE3C`, `0x37F379`, `0x37FC1A`, `0x380221`, `0x380D23`, `0x383E6A`.
- **Lesson:** search **all** sections for pointers to Ghidra-only functions, code sections included.
- **Not a function:** `0x320C3C` (`caseD_0`, referenced from `.text:0x32166C`) is a `switch` case label. If it ever crashes, it needs a `[[switch]]` entry, not a function.
- **Branding:** the menu cursor/hover sound (`sys_menu_cursor.ogg`, Shadow's gun cock) is now Heroes' menu beep.

## 2026-11-28: Sixth crash, batch of data-referenced functions

- **The log works now** (upstream logger fix, `*> run.log`). Startup reaches:
  - the main thread (`Started thread 002796B7`)
  - `ExQueryNonVolatileSetting` with unhandled indexes `0x7`, `0x8`, `0x103` (open question: what Heroes expects there)
  - the first call into our stubs: **`IoCreateDevice`**
- **Crash 6:** `sub_67A80` → `sub_2A26A0` → … → `sub_2A2BE0` made an indirect call to the missing `0x2AE130`. Its pointer is at `.data:0x53CF24`, between `1.0f` floats (a struct with a callback). Ghidra didn't know it either.
- **Batch fix:** all **53** candidates pointed to from 4-byte-aligned `.data`/`.rdata` slots (`pointer_candidates.txt`: target right after `ret`/padding, plausible first bytes) were added to `[fixes] functions`.
  - Every one decodes without warnings in XboxRecomp2.
  - Discovery from known entry points: 2,591 → 3,144.
  - Not added: candidates referenced only from `.text` (mostly switch jump tables) or from unaligned slots (coincidences).

## 2026-11-29: Crash 8 (regression) and system settings

- **Crash 8 happened earlier than crash 7.**
  - **Cause:** I ported 3 of Shadow's 4 XAPI drive hooks. With `XMountUtilityDrive` now reporting success, startup went on into the 4th, the T:/U: mapping (`sub_279D56` = Shadow `sub_2B0164`), which was still unhooked. Its D: symlink query (`sub_279940`) then crashed.
  - **Fix:** a success stub, as in Shadow.
  - **Lessons:**
    - hooks that belong together must be ported as a group
    - a byte search for `"t:\$u\"` had been broken by shell escaping, so "not found" was wrong. Run searches from Python scripts, not shell-quoted one-liners, or verify a negative some other way (here, the Ghidra decompile shows the string).
- **`ExQueryNonVolatileSetting`:** Heroes asks for `XC_LANGUAGE` (7), `XC_VIDEO` (8), `XC_P_CONTROL_GAMES` (0xA) and `XC_FACTORY_AV_REGION` (0x103). The host used to answer "not found".
  - It now answers like a default NTSC-U console: video 0, parental 0, AV region `0x00400100`.
  - The language follows the host's Language option (`ELanguage` = Xbox codes 1–6).

## 2026-11-29: Crash 9, RenderWare init failed (partly replaced graphics)

- **The crash:** `sub_69A00` (RenderWare skeleton `main`) crashed in its epilogue with `ebp = 0`. That's a side effect.
- **The real problem:** the RW event handler `sub_67970(0xD)`, i.e. RenderWare init (`sub_67A80`), **failed**. Its steps: RwEngineInit → plugins → RwEngineOpen → RwEngineStart. So `main` ran terminate and returned, which an Xbox game never does.
- **Likely cause:** the D3D group was partly replaced. Device creation was hooked; surface creation and other D3D functions still ran the SDK's originals.
- **Re-enabled after side-by-side Ghidra checks** (same body in both games):

| Area | Shadow → Heroes |
|---|---|
| D3D surface create | `3DA0A0` → `335360` |
| D3D | `3D5140` → `330400` |
| DrawPrimitive | `3DC150` → `337410` |
| Swap/Present | `3DD560` → `338780` |
| present interval | `2DDC00` → `2AD860` (byte pattern; one of the 14 "merged after ret" functions) |
| pixel shader | `3DC790` → `337A50` |
| textures | `2DF870` → `2B6E20`, `40B363` → `35E848`, `3DD710` → `338930`, `3DD810` → `338A30` |
| dynamic VB pool | `2E67D0` → `2B2710` (Shadow global `0x55F8F0` → Heroes `0x611E40`) |

- **Still off:**
  - `2E6750`: leftover debugging, does nothing.
  - `2ED0D0`, `2DFE20`: RW changed between versions (different length/convention). Need hand-porting if textures misbehave.
  - `2C51C0`: no counterpart found.
  - midasm hooks `ClearWithQuads`, `RasterRenderQuad`, `_XbSubmitNode`, `DestructResource`, `UpdateSDLEvents`

## 2026-11-30: Crash 10, RwEngineOpen fails (diagnosed with logging hooks)

- **Temporary logging hooks** (`heroes/diag_rw_init.cpp`) showed: `RwEngineInit` → 1, plugin events OK, **`RwEngineOpen` → 0**.
- **The failing path:** RwEngineOpen → `sub_2A2BE0` → the RW D3D8 driver's system function (`0x2AE130`, pointer at `.data:0x53CF24`), request 0 = open → `sub_2AD280` (XBOXDeviceSystemOpen). That compares the requested video mode with each mode from the host's synthetic `EnumAdapterModes`.
- **Shadow hits the same thing and patches it** in its config:
  - removes the width/height `JNZ`s
  - bans the rest of the comparison, so the host's first mode is accepted
- **Lesson:** Shadow's `[fixes]` (`invalid_instructions`, `banned_addresses`) are fixes for **shared SDK/RW code** too, not only Shadow addresses. Dropping them all was a mistake, like excluding all of `patches/`. `tools/xbe_tools/port_fixes.py` finds Heroes equivalents by masked byte context.
- **Ported** (each compared byte for byte):

| Fix | Shadow → Heroes |
|---|---|
| D3D device-creation infinite loops | `3D5A6A` → `330D2A`, `3D47BA` → `32FA7A` |
| entry-point hardware access (24 bytes) | `2AFB53` → `27972B`, plus the entry `functions` entry (size 0x72) |
| driver-open mode check | `2DD6B3`/`2DD6BC` → `2AD308`/`2AD311`; ban `2DD6D3–2DD716` → `2AD328–2AD364` |
| `UpdateSDLEventsMidAsmHook` (host window/input loop) | `2AFBBC` → `279794` (entry + 0x69) |

- **Also fixed:**
  - `0x2AE130` had been added (crash-6 batch) with a size that swallowed its 20-entry **jump table**. It now has size 0x280 and a `[[switch]]` (`jmp` at `0x2AE141`, table `0x2AE3B0`).
  - My earlier "all 53 decode cleanly" check was broken. Rechecked properly: 3 of 109 `[fixes] functions` had warnings (`0x20026`, `0xA0003`, `0x1F0002`; round numbers, not functions) and were removed.
- **Not ported yet** (Shadow config):
  - "XboxSignature flag on RenderState" (2 × 13 bytes)
  - XGraphics variables ban
  - 8 jump tables mid-function in the CRT area
  - `0x35E884`–`0x35ED1F`, `0x365DE0`–`0x36629F`, `0x362304`–`0x36279F`
  - Shadow's `[fixes] functions` list (215 entries)

## 2026-11-30: Crash 11, wild jump in RwEngineStart (and a better method)
Symptom: access violation in `sub_334270` (D3D texture-transform update, = Shadow `0x3D8FB0`) during `RwEngineStart`, no `.dmp`.
The host RIP was mid-instruction: a wild jump, not a bad load.

Three separate problems, found in order:
1. **Zeroed x87 state on every guest thread** (`cpu/guest_thread.cpp`, upstream bug, still in upstream).
   `memset(&x86Context, 0, ...)` set all 8 x87 tags to 0 ("in use"); a real CPU starts with them empty (3).
   The generated code assumes an empty x87 stack at function entry (`X87_ASSUME_DEPTH`), so every thread broke
   that from the start. Fix: `x86Context.fpu = X87FPU{}` after the memset. Found with `HEROES_X87_ASSUME_CHECK`.
2. **D3D dirty flags polluted by the import table**. D3D `SetRenderState` (Heroes `0x32D751`, Shadow `0x3D2481`)
   ORs `[esi*4+0x386708]` into the dirty-flags word `0x33B798`. `0x386708` is the kernel import thunk table
   (entries `0x80000000|ordinal`), which the host fills with its own values, so garbage bits mark D3D state dirty and
   update functions run on nonsense state. Shadow removes the instruction (`invalid_instructions`, 13 bytes); now
   ported. Shadow's other "XboxSignature" patch (`0x32107F`) is Shadow game code with no Heroes counterpart.
3. `sub_334270` then switched on an out-of-range index (`ebx` no longer 0 → texture-transform path with flags 0).
   With `debug = false` the switch `default` is `X86_UNREACHABLE()`, so clang jumped through its own table into garbage.

Method changes (do these before guessing next time):
- `[main] debug = true` in `recompConfig.toml` during bring-up (XboxRecomp2 docs: "enable till game stable").
  Unhandled switch indexes and missing functions then abort with a message naming the address.
- `trust_callee_returns = false` (docs default; Shadow used true). Wrong trust corrupts ESP/registers silently.
- `heroes/crash_logger.cpp`: vectored handler that logs the guest address of an access violation and the guest
  registers (it tries each host register as `&ctx`). Safe probes use `VirtualQuery`: clang-cl's `__try` doesn't catch
  hardware faults in the same function without async exceptions.
- `-DHEROES_X87_ASSUME_CHECK=ON` (CMake): checks the recompiler's x87 depth assumptions at runtime and logs
  `x87 stack depth assumption failed in sub_X (generated line N)`. Slower; turn off once stable.
- `xboxrecomp2.exe stats <config>` with debug on lists functions cut short (OverlappingInstruction,
  UnsupportedControlFlow, unrecognised instructions). Almost all are data decoded as code (0 callers). Real ones:
  - `sub_3221A0` (+ code near `0x322BF2`): MMX (`paddusw`, `pmullw`, `pavgw`, ...) the recompiler can't translate,
    probably the Sofdec movie decoder. Will matter for FMVs.
  - `0x27BDE4`: writes the GDT (`sgdt`, far jump). Shadow's copy (`0x2B18FC`) isn't handled either; likely unused.

## 2026-11-30: Crash 12, wrong calling convention on the RtlCreateHeap hook
Debug mode reported `Unhandled switch index at 0x33163B: 86`: D3D `SetRenderTarget` got a depth buffer whose format
byte was 0x80. Traced back: CreateDevice's present parameters had BackBufferFormat 0 / AutoDepthStencilFormat 0x80,
because `main()` (sub_69A00) passed RenderWare a pointer 0x18 bytes below its settings block.
- Logging guest ESP around each RW event showed event 0x10 returning with ESP 0x18 too low and EBP = 0.
- Cause: `HeapCreate` (sub_278152) calls `RtlCreateHeap` (sub_276C91, 6 args, `ret 0x18`) and then pops ESI/EBP.
  Upstream hooks it with the cdecl `GUEST_FUNCTION_HOOK`, which leaves the 6 arguments on the stack. Shadow's
  callers restore ESP from EBP, so it never showed there. Fix: `GUEST_FUNCTION_HOOK_STDCALL`.
- New check: `tools/xbe_tools/hook_abi_audit.py` compares every active hook's popped bytes (from the macro and the
  host signature) with the original's `ret N`. All other 96 hooks match (2026-11-30).

## 2026-11-30: Crash 13, untranslated D3D render-state handler (and 31 more data-only functions)
Indirect call to guest 0x32DF10 from SetRenderState (sub_32D720): complex render states (index >= 0x88) go through
the handler table at 0x339948; 3 of its 30 handlers were never translated (0x32DF10, 0x32D9F0, 0x32ED70).
The 2026-11-28 sweep only kept pointers to functions Ghidra had marked, and Ghidra hadn't marked these.
New sweep (no Ghidra-label requirement): targets in code_pointers.txt that are not translated, not a known `loc_`
label, start right after ret/int3/nop, and disassemble cleanly (`tools/ghidra_scripts/FuncSize.java`). 32 functions
added to `[fixes] functions`, mostly 0x23-byte vtable stubs in game code. 0x12078 was rejected (int3 padding).
Still open from that list: .text->.text pointers into the CRT string functions (0x27C5C0, 0x27C748; memmove is hooked).

## 2026-11-30: Crash 14, half-ported texture hooks (and the half-hooked file API)
RenderWare init now completes. Right after, two host threads crashed together: the render thread uploading a
texture with a null GPU resource (`CopyDynamicTextureToGPU`), and the main thread inside o1heap (free list corrupted).
- Cause: Shadow replaces every texture RenderWare creates with a host `GuestTexture` (Shadow sub_2DFE20). The other
  texture hooks (RasterUnlock 0x2B6E20, XGSwizzleRect 0x35E848) rely on that, but the creation hook was still
  `#if 0` (unmatched). They treated a 20-byte Xbox texture header as a GuestTexture: pixel data was copied through a
  garbage `mappedMemory` pointer into the host heap, and an upload was queued for a texture with no GPU resource.
- Heroes' version is sub_2B7430 (found through its only call to XGSetTextureHeader, 0x35F8CA). Same body, different
  registers: raster in EDX, mip-count struct in ECX, format in EAX, plain ret (Shadow: ECX, EAX, stack arg, ret 4).
  The hook was rewritten for Heroes' registers.
- Also ported in the same group: rwD3D8NativeTextureRead (Heroes sub_2B8920 = Shadow sub_2ED0D0), which uploads TXD
  textures. Reads RwTexture** from the stack argument instead of Shadow's post-call ECX.
- The same "half a subsystem" pattern existed in the file API: CreateFile/ReadFile/SetFilePointer/FindNextFile were
  hooked, WriteFile/GetFileSize/GetFileSizeEx/SetFilePointerEx/FindFirstFile weren't. Identified by the kernel imports
  they call (NtWriteFile 0x38662C, NtQueryInformationFile 0x386634, NtQueryDirectoryFile 0x3866C4 slots) and enabled.
- New: `kernel/heap.cpp` heap check (kHeroesHeapCheck): tracks live blocks, logs and skips frees of unknown pointers,
  runs o1heap's invariant check after each operation. Also fixed FreeBlock(NULL) freeing the guest memory base.
- `tools/xbe_tools/minidump.py --thread <id>` shows any thread's backtrace (the dump has all threads).
- Lesson (again, see crash 9): when porting a hook, port its whole group. Remaining `#if 0` groups were reviewed
  2026-11-30; the rest are Shadow-only features or functions Heroes doesn't have.

## 2026-11-30: Crash 15, CRI file cache hits the C runtime's 512-stream limit
After crash 14's fixes the game reached the sound bank loader (sub_26B220) and read a field of a NULL file buffer.
- The log showed 3,375 `Failed to open ... errno 24 (Too many open files)`. CRI's file cache (`wxfic_cache_file`,
  callback sub_2F6370 of the directory walker sub_2FA1D0) opens every file on the disc at startup and keeps the
  handles. Each guest handle is a host std::fstream, and the MSVC runtime allows 512 open streams by default.
- Fix: `heroes/file_limits.cpp` raises it with `_setmaxstdio(8192)` before main.
- Also: `XSetFilePointerEx_r` (upstream) took the LARGE_INTEGER distance as one int32, so arguments after it were read
  one slot early and the hook popped 0x10 instead of 0x14. Heroes wrapper `XSetFilePointerEx_Heroes` (64-bit distance).
  Found by hook_abi_audit.py right after enabling the file-API hooks.
Result: init completes, sound banks and the SEGA logo load, the main loop (event 0x12) starts its first frame.

Crash 15b: first frame calls guest 0x2D56D0 (a `jmp [0x638380]` thunk) that was never translated. It is installed as a
function pointer by code (`mov [mem], imm`), so the data-section sweep couldn't see it. New sweep over immediates in the
generated code (stored/pushed values that point at untranslated code right after ret/int3/nop): 0x2D56D0 and 0x27BD8A
added; the other hits were constants or data.

## 2026-11-30: Crashes 16-18 (first frame)
- **16, GPU device lost** (D3D12 `0x887A0005`, Vulkan `VK_ERROR_DEVICE_LOST` too, so not backend-specific). Bisected
  with temporary env switches (`HEROES_SKIP_TXD_UPLOAD`, `HEROES_SKIP_DYNAMIC_UPLOAD`): the dynamic upload path
  (RasterUnlock + XGSwizzleRect -> CopyDynamicTextureToGPU, Shadow's FMV path) got a 512x512 **P8** texture. It sized
  rows from the 8-bit source but described the copy as 32-bit texels, so the GPU read 4x past the upload buffer.
  Fix: the XGSwizzleRect hook sends formats that need conversion (or whose bytes/pixel differ from the host texture) to
  CopyTextureToGPU, which unswizzles and converts palettes; the dynamic path now refuses (logs) mismatched formats.
- **17, `_setjmp3` read guest 0xC**: NtTib.ExceptionList (fs:[0]) started as 0 instead of EXCEPTION_CHAIN_END
  (0xFFFFFFFF). Fixed in `cpu/guest_thread.cpp` (upstream bug, like the zeroed x87 tags in crash 11).
- Not a bug: `font/a_euascii15.met` / `a_euascii.txt` "file does not exist". The font loader probes 00..15 and only
  00..02 exist on the disc.
- **18, DSOUND read guest 0x12** on a CRI thread: CRI's ADX player called the IDirectSoundBuffer_SetCurrentPosition
  wrapper (Heroes 0x33F3CC, unhooked), whose Xbox internals ran on a host buffer. Shadow's SetCurrentPosition and
  Unlock hooks were never matched. Matched by bytes: SetCurrentPosition 0x33F3CC (= Shadow 0x3E4258), Unlock 0x33E6D8
  (= Shadow 0x3E34B8, `xor eax,eax; ret 0x14`). Shadow's SetMixBinVolumes has no Heroes counterpart.
  New check: scan for library functions called from outside the library that aren't hooked (DSOUND: the rest are
  DoWork-style globals, a wrapper to a hooked internal, and IDirectSound_Release at shutdown, noted for later; D3D: the
  25 unhooked ones are unhooked in Shadow too, or Shadow-only patches).

## 2026-12-01: Timing, input, intro movie
- **Too fast**: Heroes advances one fixed step per frame and relies on Present waiting for the 60 Hz vblank. The host
  only blocked when the swap chain queue was full (startup ran at 800-1200 presents/s). `D3DDevice_Swap` now paces
  Heroes to 60 Hz with the host FramePacer (loading screens were already paced). Higher FPS = opt-in later.
- **No input**: Heroes polls with XGetDeviceChanges -> XInputOpen/XInputGetCapabilities -> XInputGetState. Only
  GetState was hooked (Shadow replaces its own handle-table function instead, Shadow sub_2AAC20, which Heroes doesn't
  have). `heroes/xinput_ports.cpp` replaces the five XPP functions; handle = port + 1, as the host's GetState expects.
- **Black intro movie** (three host bugs):
  1. `ConvertFormat` had no entry for X_D3DFMT_LIN_A8R8G8B8 (0x12) -> R8_UNORM; the lock buffer was 1/4 the size the
     game wrote into (physical heap corruption). Mapped to B8G8R8A8; unmapped formats are now logged.
  2. Linear textures never go through XGSwizzleRect, so nothing uploaded them. RasterUnlock hook now uploads linear
     textures. Lock buffers are sized with max(host, Xbox) bytes per pixel.
  3. `ProcSetTexture` computed the linear-texture coordinate scale before storing the new texture, so the movie got
     the previous texture's scale (1) and clamped to its edge (one line at the top). Store first, then compute.
- **Streaked attract movie**: dumped the uploaded frames (they were already streaked) and re-read the raw lock buffer
  with candidate pitches offline: 2880 (720*4, Xbox linear pitch, 64-byte aligned) fits, the host returned 3072
  (256-byte aligned). The attract movie writes with the Xbox pitch regardless of what LockRect returns. LockRect now
  returns the Xbox linear pitch for linear textures. Ruled out on the way: untranslated MMX (never executed), the
  MMX helpers (checked), `optimize_mmx` (off gave identical output).
- Never send keyboard input to the owner's desktop from a script; capture only the game window (PrintWindow).
- **Invisible dialog text**: the fonts are 256x256 P8 textures decoded from PNG at runtime. Two host issues:
  1. P8 is converted to 32-bit at upload with "the palette locked last" (`g_currentPaletteData`). Now per raster:
     RasterLockPalette records each raster's palette, RasterUnlockPalette (0x2B7030, newly hooked) re-uploads.
  2. (the actual cause) My crash-16 routing sent P8 uploads to `CopyTextureToGPU`, which reads the texture's guest
     `Data`. But the lock handed out the host buffer, so the swizzled pixels only exist at XGSwizzleRect's destination;
     the guest Data was stale. `CopyTextureToGPU` now takes a source pointer; the XGSwizzleRect hook converts from its
     destination and keeps a copy in mappedMemory for later palette re-uploads.
  Found by dumping the converted upload (a repeating block pattern instead of glyphs).
- Open (cosmetic): a thin vertical line before the lowercase "y" in "your" in the save dialog. Probably a neighbouring
  glyph sampled at the quad edge (bilinear, 1080p vs 480p). Compare with xemu before changing anything.

## 2026-12-01: Story select and Seaside Hill load (owner test)
- **Crash loading Seaside Hill**: indirect call to untranslated 0xA7240 (stage setup sub_62F70). It is in
  code_pointers.txt but follows a `jmp rel32` (tail call) instead of ret/padding, so the earlier sweep skipped it.
  Sweep widened (ret, ret N, jmp rel32/rel8, jmp [mem], padding): 9 functions added. Checked: no `.data` pointer
  lands on a `loc_` label inside a translated function.
- **"Not enough free blocks / free 0 more"**: Heroes calls the real XAPI GetDiskFreeSpaceEx (Shadow hooks its own
  wrapper). `NtQueryVolumeInformationFile` was an empty stub; it now answers FileFsSizeInformation (3) and
  FileFsFullSizeInformation (7) with an 8 GB drive, 4 GB free, 16 KB clusters.
- Open, graphics (next): noise in cutscene subtitles, the loading screen's MISSION text and side panels; Story select
  character models with wrong textures/shading (Knuckles faceted, Shadow/Big/Omega textures). Stray lines next to some
  glyphs ("|y", line above "the"). `[texfmt]` log added to list the Xbox->host format pairs actually used.
- **Seaside Hill crash 2 (0xAB040)**: stage object `create` functions in .data definition tables, many right after a
  jump table. Found by a prologue scan (`mov ecx, [0x5456D8]`): 15 functions added.

## 2026-12-01: Seaside Hill crash 3, full raw pointer scan, frame trace
- **Crash in mid-stage (after the gate forcing the Power character, at a loop)**: indirect call to untranslated
  0x2637B0 (from sub_261B80), referenced only from .rdata 0x3CCABC and placed right after a jump table.
- **Full raw scan** (replaces the piecemeal sweeps): every 4-byte word in every non-code section that points into a
  code section at an untranslated, 16-aligned address with a plausible boundary before it: 72 hits. Each was checked
  in Ghidra with `tools/ghidra_scripts/WhatIsAt.java` (instruction start / mid-instruction / data / undefined).
  6 real never-disassembled functions: 0x14EA0, 0xB6B80, 0x113BC0, 0x18C1A0, 0x195CB0, 0x2637B0. The rest: bytes in
  the middle of instructions, code inside known functions, and C++ exception unwind funclets (0x3297C0...).
  Pitfall: the mapping file writes addresses in UPPERCASE hex; a lowercase-only regex silently drops most of them.
- **Save "free 0 more blocks" (real cause)**: the host's `NtOpenFile` always returned -1, so XAPI GetDiskFreeSpaceEx
  (sub_2791A1) failed before it reached `NtQueryVolumeInformationFile`. Opens with FILE_OPEN_FOR_FREE_SPACE_QUERY
  (0x800000) now succeed with a placeholder kernel object; all other opens are unchanged.
- **"Slow loading" log spam**: one vertex shader logged "NOT in shader cache" 51,764 times (only 5 real compiles;
  the second-level cache finds the rest). Now logged once per hash. `[loadprof]` (heroes/load_profile.h) prints file
  read and texture upload time every 5 s while loading, to find where load time goes.
- **Unhooked D3D functions Heroes calls but Shadow doesn't** (from d3d_unhooked_external.txt, decompiled):
  0x32B5A0 = D3DDevice_CopyRects (NV2A blit, called from RW 0x2B93E0: never copies on the host);
  0x32D780 = viewport offset/scale from the guest device's viewport fields (RW skin setup 0x2C3F40: wrong if the
  host's SetViewport hook doesn't update them); 0x32AF30 copies 0x300 bytes of device state; 0x32C1D0 display mode
  query; 0x32CE70 CreateVertexShader; 0x32E9D0/0x32EA60 NV2A state writes; 0x3353F0 CreateSurface wrapper;
  0x3389E0 create texture + surface; 0x338AC0 returns 1. Candidates for the open graphics bugs, not yet proven.
- **Black right strip in stage (1536 of 1920)**: not scissor (`g_scissorTestEnable` is never set; scissor follows
  the viewport) and not a viewport (`[vp]` saw only full-screen 640x480 and 256x256 2,2 252x252).
- **Frame trace (F9)**, `gpu/frame_trace.inl`: records the next frame's render-target changes, clears, texture
  updates and draws (state + textures T<id>) to frame_trace_<n>/trace.txt and reads every used texture back from
  the GPU into T<id>.dds. Replaces the one-off `[p8dump]`/`[vp]` dumps for rendering bugs.

## 2026-12-01: First full Seaside Hill run, frame-trace findings
- Owner played Seaside Hill to the goal and into the special stage and Ocean Palace (no crash).
- **Create crashed**: XCreateSaveGame (sub_278CC7) -> CreateDirectory (sub_27A04F) -> `NtCreateFile`, an empty stub
  that returned success without a handle; the game then closed its stale variable (the path pointer) as a handle.
  `NtCreateFile`, `NtWriteFile`, `NtQueryInformationFile` (FileNetworkOpenInformation) are now real
  (kernel/io/file_system.cpp, through ResolvePath: u:\<id>\ -> save folder). Other callers now get real handles too:
  sub_27A577 (metadata writer), sub_27A65E, sub_3230B4, sub_339200 (not yet checked).
- **Garbled runtime text (subtitles, MISSION text, hint text, HUD icons)**, frame traces 1/2: RenderWare keeps the
  D3D lock pitch as the raster stride, the game draws into RW's linear copy with it, and RW's unlock swizzles with
  XGSwizzleRect(Pitch = 0) = tight rows. The host reported width * max(host, Xbox) bytes (1024 for a 256-wide P8
  texture whose host copy is 32-bit). Swizzled textures now report width * Xbox bytes per pixel.
- **Black strip right of x=1536 in stages**, trace 3: the 640x480 back buffer is drawn with a 512x512 depth surface
  (host 1536x1152); D3D12 clips to the smallest attachment. Host depth textures are now at least back-buffer sized
  (Heroes_UpscaledDepthResolution in gpu/video.cpp).
- **Movie tear** (moves between runs): not a write-after-unlock race ([fmvdiag]: no rows change after unlock), and
  VSync presents without tearing. Still open; next: F9 on a torn frame to see if the movie texture itself is torn.
- **Story select models**: their textures read back correctly (trace 0 contact sheet). Most skinned draws
  (VS type 2, shaders from ShadowRecomp's prebuilt cache, hash 0 in the trace) have no texture bound. Open: compare
  with xemu; suspects are lighting/env-map constants and textures bound through unhooked paths.
- **Save not found after restart**: the host's `u:\*` save search (XFindFirstFile) only reported a save if Shadow's
  `Save.dat` existed. Heroes writes the stock XAPI layout (save/SaveMeta.xbx + save/SAVEDATA); the search now also
  accepts SaveMeta.xbx.
- **Movie tear is not in the data**: a temporary check compared every movie frame at unlock with the previous one:
  1,200 frames, all fully changed, none partial. Frame traces also show the movie texture and the frame untorn. So
  it is presentation: D3D12 presents with SyncInterval 0 when present-wait is available (plume), relying on DWM.
  Next: compare with GraphicsAPI = "Vulkan".
- **Black behind subtitles**: the movie texture is complete with alpha 255, drawn with the same blend state as in
  the intro (which shows). Suspects: texture-stage state left over from the subtitle font, or vertex alpha 0. The
  frame trace now logs stage 0/1 combiner state and the first DrawPrimitiveUP vertex.
- **Save/load milestone reached** (owner, 2026-12-01): save created, found and loaded after a restart.
- **Uninitialized TEXCOORDINDEX / BUMPENV in SetTextureStageState commands** (ShadowRecomp host): the game-thread
  flush copied ADDRESS*/filters/COLOR*/ALPHA*/RESULTARG but never TEXCOORDINDEX or BUMPENV*, so the render thread
  used leftovers from the reused queue slot (traces: 0xA1E4CAD8, 0x96340B10, ...). A "generated" value skips the
  linear-texture texcoord scale (movie sampled outside the image -> black behind subtitles) and drives env-map
  texcoord generation (likely the glossy/faceted Story select characters). Now copied from the guest stage array.
- **Loading-screen side panels**: drawn from two 32x32 DXT1 textures (T2/T5 in that trace) whose Xbox header says
  32x32; the striped/garbled look is in the texture itself. Needs the xemu reference to tell whether the size or the
  content is wrong.
- Frame trace now also saves `T<id>.guest` (mip 0 from guest memory) and works on Vulkan (checked with
  `HEROES_FRAMETRACE_AT=900`). `tools/xbe_tools/xbtex.py` decodes it (DXT1/3/5, swizzled A8R8G8B8/X8R8G8B8, P8 as
  indices); verified identical to the GPU copy for 512x512, 256x512 and 128x16 textures.
- Loading-screen reference (Dolphin): left panel plain red, bottom band plain blue. Ours draws 32x32 DXT1 textures
  whose top rows are the right solid colour and the rest garbage. All 1-level 32x32 DXT1 textures in the disc's
  loose TXDs have full 512-byte data; the panel textures are probably in a PRS-compressed .one.
- **Movie black behind subtitles (real cause)**: UpdateHostTextureScaling runs on the RENDER thread but wrote the
  linear-texture texcoord scales through CopyVertexShaderConstant into the GAME thread's constant array, uploaded
  at the game thread's next flush. In a cutscene the subtitle font's SetTexture (swizzled, scale 1) overwrote the
  movie's 720x480 scale first. Scales now go straight into the render thread's constant banks and are recomputed
  per draw. (The TEXCOORDINDEX fix above was also needed but was not the cause.)
- **Inline push-buffer draws were dropped**: Heroes' three BeginPush users (RenderWare clear-with-quads sub_2AD8B0,
  RwRasterRender sub_2B8D70, Im3D < 8 KB sub_2BC0E0) push NV2A SET_BEGIN_END + INLINE_ARRAY; the host's EndPush freed
  the buffer unread. EndPush now decodes those two methods into DrawPrimitiveUP (Shadow hooks the same three spots
  with address-specific midasm hooks: ClearWithQuads, RasterRenderQuad, _XbSubmitNode, never ported).
- **Story select shading (open)**: textures and stage state are now valid; most character parts are untextured and
  coloured by the skinning vertex shader (v4 diffuse absent -> default), and shiny parts use VS-computed reflection
  texcoords (stage 1, TCI 1). Wrong colours/facets therefore point at the skin VS constants (lights, material, view
  matrices) or a mismatched shader from ShadowRecomp's prebuilt cache (hash 0 in traces). Next: log VS constants
  per skinned draw. Shadow's skin material/light hook (_rpSkinXboxSetMaterialColor, push-buffer constants) has no
  Heroes counterpart: Heroes' code never emits that push pattern.
- **Tearing** also on Vulkan per owner's monitor photo; VSync reaches both swap chains (D3D12 no tearing flag,
  Vulkan mailbox/FIFO). Movie data and rendered frames verified untorn. Open: driver/display side.
- **Tearing: solved (not a code issue)**. The owner's NVIDIA Control Panel forced "Vertical sync: Off" globally,
  which overrides the swap chain on D3D12 and Vulkan. Visible in movies (30 fps, large frame-to-frame changes), barely
  in 60 fps gameplay. Fix: per-program setting for HeroesRecomp.exe = "Use the 3D application setting".
  When a tester reports tearing, ask about driver V-Sync overrides first.
- **Story select chrome look (investigation, 2026-12-01)**: `tools/xbe_tools/vshdis.py` disassembles the Xbox VS
  programs the trace now saves (vs_<hash>.bin). Main skin shader DFAE999D: 2-bone skinning (v1 weights, v2 indices,
  bone palette c[-88..]), WVP c[-95..-92] + offset c[-96], lighting oD0 = c[95] (material) * (c[-91] ambient +
  c[-89] light colour * max(0, -N.c[-90])). Same shaders in Story select and Seaside Hill; lighting constants sane in
  both. Story select frame shows chrome-like reflections (Knuckles' head, Sonic's quills): parts drawn with shader
  CEE36C8C (stage 0 diffuse*tex, stage 1 env map * TFACTOR, oT1 from c[93]/c[94]). Ruled out: render-state indices
  (no state added after XDK 5000), NORMPACKED3 conversion, missing oT outputs, eye texture matrices (identity).
  Next: trace now logs TFACTOR and all 4 stages incl. arg0/result.
- **Story select chrome + loading-screen panels: one cause (fixed)**. CopyTextureToGPU (and CopyDynamicTextureToGPU)
  copied compressed (DXT) mips with one memcpy, ignoring the upload buffer's 256-byte row padding. Rows narrower
  than 256 bytes (DXT1 < 128 px wide, DXT3/5 < 64 px) were read at the wrong stride: squashed image + data past the
  texture. Story select's 64x64 DXT1 sphere-map reflection textures became garbage at full gloss strength (chrome);
  the loading screen's 32x32 DXT1 panel textures showed stripes. Found by comparing T<id>.guest with T<id>.dds;
  `tools/xbe_tools/tracecheck.py <trace dir>` now does that for every texture in a trace.
- **Loading speed**: [loadprof] shows file reads ~8 ms and texture uploads 13-27 ms per 5 s while loading, so the
  time is in the game's own code or in waits. Next: a sampling profiler of the game threads during a load.
- **After the DXT row fix (owner, 2026-12-01)**: stage loading screens and gameplay look right, chrome gone. Story
  select: faces (eyes/mouths) of Sonic/Tails/Knuckles missing and some parts look see-through. Faces were visible
  in the capture before the fix (Sonic's eyes), so correct small mips changed the outcome. Face draws use shader
  A8B7BE7A (texture -> TEMP, MULTIPLYADD(tfactor, diffuse, tfactor), TEMP x CURRENT; alpha = tex.a x diffuse.a)
  with alpha blending. The fixed-function PS implements TEMP and MULTIPLYADD. Next: F9 on Story select, check the
  face texture's mips/alpha with tracecheck.py and the face draws' blend/alpha-test state.
- **Sampling profiler (F10)**: heroes/sampling_profiler.cpp samples every thread's instruction pointer (suspend,
  GetThreadContext, resume; no allocation while suspended); waiting threads are attributed to the nearest return
  address into the exe's code sections. profile_<n>.txt -> `tools/xbe_tools/profsym.py <profile> <exe>`.
  Unattended: HEROES_PROFILE_FRAMES=<start>,<stop>. Tested 20 s during startup without problems.
- **Load profiles (first try)**: during Story select and stage loads no thread is busy (main game thread ~2%
  running, render thread idle waiting for commands): loading time is waiting, not computation. The first profiler
  version attributed waits by scanning the stack for any exe address (stale values); it now unwinds with
  RtlLookupFunctionEntry/RtlVirtualUnwind and records up to 8 exe frames per sample; profsym.py shows
  "host function <- first game function (sub_XXXXXX)". Owner's load profiles need re-taking with this version.
- **Story select (after DXT fix)**: up close the models are flat-shaded/faceted and face features misplaced (Cream's
  eye a black hole), smooth in xemu and in gameplay. Hypothesis: Xbox NORMPACKED3 normals declared to the GPU as
  FLOAT3 but the vertex buffer not CPU-patched -> garbage normals and shifted following elements (texcoords). The
  trace now logs each draw's vertex layout (host elements + Xbox stream types, patch flag, strides).
- **Vertex buffer cache keyed by layout (fix, 2026-12-02)**: Story select draws the same character vertex bytes
  with two layouts (position+normal, stride 24 after patching; position+normal+texcoord, stride 32). The static VB
  cache (GetGuestVertexBufferIndexed) was keyed by a hash of the Xbox bytes only, so whichever pass came first
  decided the converted layout for both: faceted shading and misplaced face textures. The key now also covers
  the Xbox/host strides and the stream's element types. (Layouts are the same in Story select and the special stage;
  NORMPACKED3 conversion itself checked correct.)
- **Load profiles with call chains**: Story select "load" read only ~17 small chunks in ~8 s; the main thread spends
  ~95% in the 60 Hz present pacing, running the menu state machine (sub_464A0: per-frame update of the current menu
  screen until it reports done) and the main loop (sub_69A00); CRI threads (sub_2ED960) wait on the emulated vblank.
  Nothing stalls; the load advances once per frame. Next: owner times the same loads in xemu for a baseline before
  changing anything.
- tracecheck.py: `mapped=1` textures (written through the host lock buffer) always differ from their stale guest
  Data; that is expected, not an upload bug.
- **Per-draw capture (frame trace "steps")**: during an F9 trace, after every draw into the back buffer a region of it
  is copied out (steps/D<draw>.dds, numbered like trace.txt). Region HEROES_TRACE_REGION=x,y,w,h, default the Story
  select Team Sonic panel (180,180 400x600 at 1920x1080); capped at 600 steps. Verified on the title screen.
- Ruled out for slow loads (2026-12-02): guest clock (QPC = RDTSC at 733 MHz, matched), CRI vblank rate (240 Hz made
  no difference), frame rate (steady 60, 0 immediate presents), Sleep granularity (no sleeps during loads). Loads
  advance once per frame and need ~3x the frames xemu needs. Profiler call chains inside recompiled code are not
  reliable (LTCG folding/inlining), so the next step is reading the loading code in Ghidra.
- **Story select depth (real cause, 2026-12-02)**: the per-draw capture showed Knuckles' head painted over his
  muzzle: depth testing enabled (z 1/1, LESSEQUAL) but no depth buffer bound (ds none). Two host differences:
  1. BeginCommandList reset the depth binding to none every frame. On the Xbox the bound render target/depth are
     device state that persists; RenderWare re-binds only when its cached pair (0x611D54/58) changes, so a scene that
     never switches render target (Story select) lost depth from its second frame on. Now restored each frame
     (g_boundDepthStencil); a destroyed surface falls back to the stand-in below.
  2. Xbox D3D SetRenderTarget(rt, NULL) still programs the NV2A zeta surface (address 0, previous pitch), so depth
     test/write/clear keep working on hardware (xemu emulates this). The menu camera (title/Story select) has no
     z-buffer raster ([camz] log). The host binds a 1024x1024 stand-in (g_nullZetaStencil) when no depth surface is
     bound.
  Found with: steps capture, trace `ds`/`func` fields, [rtdepth] host stacks (RtlCaptureStackBackTrace: recompiled code
  doesn't store guest return addresses), [camz] camera z-buffer log.
- **Frozen game clock (fix, 2026-12-03)**: kernel *data* exports are variables read through the kernel thunk table
  (0x386620). Nothing filled KeTickCount's slot (0x3866A0), so it kept the marker 0x8000009C and the game's
  GetTickCount (sub_278215, `return *(*0x3866A0)`) read a constant: the game's millisecond clock never moved.
  Shadow hooks its own GetTickCount (sub_388458) instead. Now the slot points at a guest variable that a host thread
  updates every ~1 ms with a high-resolution timer (heroes/kernel_stubs.cpp, called from main.cpp before the entry
  point). Other data exports Heroes imports (all unfilled, all constant on hardware): LaunchDataPage, XboxHDKey,
  XboxSignatureKey, XboxAlternateSignatureKeys, HalDiskCachePartitionCount, XboxHardwareInfo, ExEventObjectType,
  XeImageFileName, HalBootSMCVideoMode, XePublicKeyData, XboxKrnlVersion, PsThreadObjectType, IdexChannelObject.
- Read sites during loads (deeper stacks): texture reads come in fast bursts on the main thread (0.2-0.3 ms apart);
  most of a load is spent with nothing to read, which fits game logic timed with the frozen GetTickCount.

### 2026-12-04: stray vertical lines beside dialog letters (fixed)
- The dialog font is a 512×512 P8 atlas (24×24 cells, packed edge to edge, nearest filter, clamp) that the game fills as
  letters are needed. One cell is solid white (probably the line-break character: stored but never drawn).
- Each letter is drawn twice: a black shadow quad at (x+2, y+2) and the white letter at (x, y), with exact integer
  positions and texcoords (frame trace with all four vertices).
- Cause: on the 3× upscaled backbuffer, whole guest coordinates fall exactly on host pixel centres. The pixel on a quad's
  left edge is covered (top-left rule), but its interpolated texcoord came out a hair under the edge value
  (191.99998 instead of 192), so nearest sampling read the neighbouring cell's last column.
  The Xbox evaluates the sample exactly.
- Fix: `FlushViewport` moves the host viewport up-left by 1/32 host pixel (`kEdgeTieBias`). Edge ties land just inside
  the quad, and coverage of exact edges is unchanged.
- Frame trace now logs stage 0's sampler (`smp0 f<min>/<mag>/<mip> a<u>/<v>`, plume enums) and every vertex of
  DrawPrimitiveUP draws with up to 4 vertices.

### 2026-12-05: Omochao is silent in the special stage (original behavior, not a bug)
- Voice playback: `sub_15090(voice, priority, owner)` picks a voice player (TObjSERIF table at `0x548724`) and calls
  ADXT_StartAfs (`sub_2EECF0`) on `SH_VOICE_E.afs`, only if the byte at `[0x59A490]+0x17` is set.
  CRI's 16 ADXT players are at `0x6553A0` (0xC0 each; +1 state, +0xAC name, +0xB8 AFS sector, +0xBC sectors);
  voice players are 2 and 3. CRI error messages land in `0x6531C0`.
- Hints: `sub_420C0` shows a hint and asks `sub_417F0` for its voice in the table at `0x3DDE58`
  (8 bytes: int voice file, short hint id, short speaker; 13 = Omochao), and plays nothing for -1.
- The special stage (stg40) shows hints 705-711 (`font/hint040e.bin`). Their table entries are all voice -1, and
  `SH_VOICE_E.afs` has no special-stage Omochao file. Seaside Hill's tutorial hints (`TUT00_Hxx_OC`, AFS 4717+) play.
- Checked by logging every ADXT player state change once per frame (temporary `Heroes_PollAdxtPlayers`, removed):
  no voice starts during the special stage.
  The GameCube version has no voice here either (owner check, 2026-12-05).


### 2026-12-05: stray vertical line in the Mission Clear "Total Score" box (NV2A 1/16 px snapping, fixed: owner test)
- The box is two fixed-function quads (left and right half, same texture) that meet at guest x = 333. In our
  projection both edges land a hair either side of 333.0 (float error), so one pixel column is drawn by both and
  the alpha blends twice: a lighter line. It was there with the dialog-font bias off too, so not caused by it.
- The NV2A doesn't keep full float precision for screen positions: the Xbox D3D library adds 0.5 + 1/32 and the
  chip truncates to 4 fractional bits (1/16 px). xemu does the same since PR #2183. After that, both edges are
  exactly 333.0 and the top-left rule gives the column to one quad only.
- Done in every vertex path with `nv2aSnapScreen(p) = trunc((p + 0.53125) * 16) / 16 - 0.5` (our coordinates use
  pixel centres at +0.5, added by the host viewport):
  - programmable shaders: `reverseScreenspaceTransform` in both `common_vs.hlsli` copies (host and XShaderRecomp);
  - fixed function: `FixedFunctionVertexShader.hlsl` projects with the guest viewport in host register c220
    (`HOST_D3DVS_FF_VIEWPORT`, written in `FlushRenderStateForMainThread`), snaps, and goes back to clip space.
- This restores hardware behavior, so it is not a toggle. The dialog-font `kEdgeTieBias` stays: those edges are
  whole numbers, which the snap doesn't change.
- Gap: the prebuilt `HeroesRecompLib/shader/shader_cache.cpp` blobs (inherited from Shadow) don't have the snap.
  They are only used when a shader's hash matches one of them.

## 2026-12-05: Phase 3 start, mod loader on Heroes
- **Whole-file replacement works unchanged**: every guest open (XCreateFile) asks `ModLoader::ResolvePath` first.
  Heroes' files are all under `DVD/`, so a mod uses `mods/<Mod>/game/DVD/<file>`. Tested with SNG_STG01.adx.
- **Heroes .one layout** (all 721 archives, 12,492 entries parsed): `u32 0, u32 size-12, u32 RW version`; a name-table
  chunk (`u32 1, u32 0x4000, version`, 64-byte names, slots 0-1 empty); then per entry `u32 name index, u32 size,
  u32 version` + PRS data (size a multiple of 4). Not Shadow's layout (0xB0 header, 56-byte records with unpacked
  sizes), so Shadow's TOneFile hooks don't apply.
- **How the game reads an entry**: `sub_52870` opens the archive as a RW memory stream, RwStreamFindChunk with the
  name index as the chunk type, then unpacks with `sub_37D60` (PRS; byte-identical to Shadow's sub_192E0). Typed
  readers on top: `sub_528F0` (TXD, 0x16), `sub_52960` (clump, 0x10), `sub_52C80` (raw copy). Their callers pass a
  **fixed-size scratch buffer** (e.g. 0x4B000 for bob.one in sub_1F7B0, 0x7D000 for character models in
  sub_77890) and the unpacker has no bound: a replacement that unpacks much bigger than the original can overflow
  it, as on PC Heroes. The mod loader logs a warning for every replacement that grows.
- **replace.ini for .one: host rebuild** (decided 2026-12-05). When the game opens an archive a rule matches, the
  host rebuilds it (`heroes/one_archive.cpp`: parse, PRS pack/unpack, write) into `<user>/mod_cache/` and serves the
  copy. The base is a mod's whole-file replacement if any. No game hooks, no recompile.
  - Tested on the whole disc: parse+write reproduces all 721 files byte for byte; pack+unpack round-trips all
    12,492 entries; our packer is 3.6% bigger than Sega's, 9 s for the whole disc.
  - Tested in game: `GAME_DISP.TXD+=` (Team Dark lives icons renamed into Team Sonic's HUD) rebuilt
    game_disp.one; a Python check confirmed only those five textures changed.
  - Archive names: `[EN_PAWN.one]` and `[DVD/EN_PAWN.one]` both work (NormalizeArchiveName drops `dvd/`).
  - Language variants: the English game loads `game_dispE.one`, not `game_disp.one` (first in-game test targeted the
    wrong one). Mods must name the archive the game really opens; the `Loading '...'` log lines show it.
- **Fixed (upstream bug)**: a mod with only `replace.ini` (no `game/` folder) has an empty commonDir, and
  ResolvePath checked `"" / path`, i.e. relative to the exe folder: the portable `save\SaveMeta.xbx` was reported
  as a mod file. Mods without a `game/` folder are now skipped in the whole-file search.
  - TXD append warns unless the RW version is 0x1400FFFF (Heroes; Shadow's check used 0x1C020037).
- **Not yet**: entries inside `.afs` (voices; Shadow hooks ADXT_StartAf, Heroes' ADXT_StartAfs is sub_2EECF0) log a
  warning and are skipped. Aura colours (`colors.ini`) stay off (Shadow's effect code).
- CRI mounts `d:\dvd` for its own file layer at startup (`sub_26A790`); its opens use lowercase paths and which
  files it touches first varies between runs, so don't expect a fixed open order in logs.
