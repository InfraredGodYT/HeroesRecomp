# Progress

What is ported, disabled or still bound to Shadow. Update with every change.

## Status (2026-12-05)
**Phase 2 milestones all reached:** boot → intro movie → title → Story Select → Seaside Hill (Team Sonic) to the goal
ring → special stage → save, quit, load (2026-12-01).
- Gameplay matches the original. Every known difference has been fixed: the clock,
  pacing, input, graphics and font bugs (crashes 1-18 and later, see `docs/notes.md`).
- Recompiler: `[speed_hacks]` off, `debug = true` (bring-up checks). Both stay that way until a decision to turn them
  on, one at a time.
- `HEROES-TODO` blocks left: **49** (65 at first build). The list is below.

## Recompiler config (`HeroesRecompLib/config/recompConfig.toml`)
- `function_hooks`: **131** addresses.
  - 94 HIGH matches from `docs/shadow-matches.md`: D3D, DirectSound, XAPI file I/O, heap, threads, timers, CRT string
    functions.
  - 37 added during bring-up, each with its reason in a comment. Among them:
    - heap internals (RtlCreateHeap / AllocateHeap / FreeBlock / ReAllocate, RtlDestroyHeap, RtlSizeHeap)
    - RenderWare thread-safety locks
    - XAPI drive mounting
    - the remaining D3D surface/draw/device functions
    - RW texture creation, native texture read and palette unlock
    - XAPI WriteFile / GetFileSize / SetFilePointerEx / FindFirstFile
    - DirectSound Unlock / SetCurrentPosition
    - the five XPP/XInput functions
- `functions`: **170** functions discovery missed (data pointers, XPP dispatch table, raw pointer scan).
- **6** data patches (`{ data = ... }`), e.g. RW driver mode-mismatch jumps and D3D SetRenderState's signature flags.
- **1** midasm hook (`UpdateSDLEventsMidAsmHook`, window/input loop) and **1** switch table (RW D3D8 driver system).

## Heroes-only host code (`HeroesRecomp/heroes/`)
- `kernel_stubs.cpp`:
  - the 8 kernel imports the host lacked (stubs that log once)
  - the KeTickCount data export, a guest variable updated every ~1 ms (the frozen-clock fix)
- `patch_stubs.cpp`: what the core needs from the excluded `patches/*.cpp` (neutral defaults, plus two host layout
  functions copied verbatim).
- `xinput_ports.cpp`: XGetDeviceChanges / XGetDevices / XInputOpen / XInputClose / XInputGetCapabilities.
- `xapi_drives.cpp`: utility drive and T:/U: mapping.
- `rw_thread_safety.cpp`, `rw_texture_fix.cpp`: ports of Shadow's RenderWare fixes, matched to Heroes.
- `file_limits.cpp`: raises the C runtime's open-file limit (crash 15, CRI file cache).
- Diagnostics: `crash_logger.cpp` (`[crash]`, `[cri]` lines), `sampling_profiler.cpp` (F10), `load_profile.h`.
  `gpu/frame_trace.inl` (F9) is also ours.

## `HEROES-TODO` blocks (49)
Find them with `git grep -n "HEROES-TODO:"`. Each is `#if 0` code that still targets Shadow, so the original Heroes
code runs unmodified there.

### Not needed: done another way
- `UpdateSDLEvents`: ported (midasm hook in the config).
- Midasm hooks `ClearWithQuads`, `RasterRenderQuad`, `_XbSubmitNode` (pushbuffer.cpp, defined but not in the config):
  the host's `EndPush` decodes the inline push-buffer draws instead (notes, 2026-12-01).
- `GetKeTickCountImpl` (`misc_impl.cpp`, Shadow sub_388458): replaced by filling the KeTickCount slot.
- `XInputOpen` (`input.cpp`, Shadow sub_2AAC20): Heroes doesn't have that function; `heroes/xinput_ports.cpp` covers it.
- `heap.cpp` VirtualAlloc / VirtualFree: Heroes doesn't link them.
- `kernel/imports.cpp`: 4 kernel imports only Shadow uses.

### Open: optional, not blocking play
Each needs a Ghidra check before porting, because the matcher found no Heroes match.
- `app.cpp`:
  - main-loop hook (Shadow sub_57630): adjusts the game's frame time for a target FPS. Belongs to Phase 4 (high FPS).
  - init (sub_11AD0): language / registry setup.
  - voice language (sub_55BE0).
- Language: `kernel/imports.cpp` XGetLanguage (sub_2ADB04) and `user/config.cpp` language variables. The game uses
  its own language today.
- `kernel/imports.cpp` XAutoPowerDownResetTimer (sub_2B17E8): a stub in Shadow.
- `audio/audio.cpp` `IDirectSoundBuffer_SetMixBinVolumes` (sub_3E4180). No audible problem reported.
- `audio/driver/sdl3_driver.cpp`: voice source detection through TObjSERIF. Heroes' address 0x548724 is now confirmed
  (notes, 2026-12-05 Omochao), but what the block changes still needs checking.
- `gpu/vertexbuffer.cpp` (sub_2E6750): vertex buffer allocation (rounds size up to 32).
- `gpu/pushbuffer.cpp` `_rpSkinXboxSetMaterialColor` (sub_2C51C0) and the RW globals it reads.
- `misc_impl.cpp`:
  - performance-counter timer (sub_116B0) and GetRdtSc
  - memcpy, memset, strstr, strcmp, strtok
  Host versions of guest functions: speed only, since the recompiled originals work.
- `kernel/io/file_system.cpp`:
  - XCreateSaveGame override, UserPathExist, CreateSaveFolder
  - CacheGameFiles stub
  - an achievements save hook (sub_2A4420)
  Saving and loading already work without them.

### Phase 3 (SA Mod Manager)
- Done another way: the 3 Shadow `.one` hooks (LoadOneFileAsync, table fix-up, OpenData). Heroes rebuilds archives on
  the host (`heroes/one_archive.cpp`, `GetPatchedOneArchive`); the blocks are now marked `Shadow-only`.
- Open: `.afs` entry replacement (Shadow's ADXT_StartAf hook), aura colours (effect spawn, EffectObject ctor,
  spin-trail table): 4 blocks.

### Shadow-only: stays off, or gets a Heroes version later
- Discord presence (`app.cpp`, `main.cpp`)
- multiplayer HUD (`gpu/video.cpp` x2)
- achievements (`user/achievement_manager.cpp` x5)
- options-menu HUD flag and sound test (`ui/options_menu.cpp`)
- voice-language live switch (`audio/audio.cpp`)
- UI sounds through Shadow's sound engine (`exports.cpp` x2)
- controller-port table and ControllerManager (`input/input.cpp`, `input/padstate.h`)
- boot log messages (`os/gamelogs.cpp` x2)

## Remaining live Shadow addresses
`python -I tools/xbe_tools/shadow_bindings.py` lists them. All are in `misc/rich_presence/shadow/shadow.cpp` and
`ui/multiplayer_hud.cpp`. Both modules are unreachable, because their `Start`/`Init`/`Draw` calls are disabled.

## Mod loader (Phase 3)
- SA Mod Manager layout: `mods/<Mod>/mod.ini`; the profile `mods/.modloader/profiles/Default.json` (or
  `profiles.json` + the selected profile) lists `EnabledMods` and `EnabledCodes`.
- Whole-file replacement: `mods/<Mod>/game/DVD/<file>`. Works.
- Single entries in `.one` archives: `replace.ini` (`[archive.one]` then `ENTRY.DFF=path`, or `TEX.TXD+=file.txd`
  to add/replace textures). Works (host rebuild, `mod_cache/`).
- Not yet: `.afs` entries, aura colours, a Heroes profile in SA Mod Manager itself, built-in codes.

## Next
1. **Phase 3: SA Mod Manager.**
   - Built-in codes for the Codes tab.
   - `.afs` entry replacement (voices).
   - A Heroes Recompiled profile in SA Mod Manager (X-Hax).
2. Optional cleanup from the "Open" list, one Ghidra-checked function at a time.
3. Phase 4 groundwork: the main-loop frame-time hook (sub_57630 equivalent) for opt-in high FPS.
