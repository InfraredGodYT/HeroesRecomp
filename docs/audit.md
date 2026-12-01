# Pre-run audit

Run this **before** a test run, not only after a crash. It finds the two kinds of problems that caused every crash so far:
- **Code the recompiler never translated.** A function reached only through a pointer.
- **Subsystems the host replaces only partly.** Heroes reaches an SDK function Shadow never used, so ShadowRecomp never replaced it.

It can't prove the game won't crash. It removes the known, checkable causes up front, so runs find new problems instead of the same kinds again.

## 1. Code reached only through pointers → `[fixes] functions`

| Source | How | Tool |
|---|---|---|
| Data pointers to functions Ghidra knows but XboxRecomp2 doesn't | compare function lists, scan all sections | `ListFunctions.java` + the comparison in `docs/notes.md` (crash 3) |
| Pointer tables embedded in code (XPP driver table) | read the table entry by entry | crash 4–5 notes |
| Aligned `.data`/`.rdata` slots pointing to a function-like start (after `ret`/padding, plausible first bytes) | `pointer_candidates.txt`, aligned slots only | crash 6 notes |
| Code operands (`push offset fn`) whose target starts right after a `ret` but was merged into the previous function | `CodePointers.java`, then filter "after ret" | 2026-11-29 |

- **Validation:** every batch is added to `[fixes] functions`, then `xboxrecomp2 stats` must show no `stopped at … (DecodeFailed/OverlappingInstruction)` for the new addresses. "Discovery from known entry points" should rise.
- **Not added on purpose:**
  - switch-table case labels (`.text` tables right behind a function, e.g. `0x320C3C caseD_0`). Those need `[[switch]]`, not `functions`.
  - unaligned or "round number" hits (constants, not pointers)

## 2. Partly replaced subsystems → hooks

`tools/xbe_tools/sdk_audit.py` checks the entry points (functions called from outside the area) of every area the host hooks into, using:
- `EntryPoints.java` per area
- `CallStats.java` for both games
- `pairs.txt` from `match_shadow.py`

| Class | Meaning | Action |
|---|---|---|
| PORT-MISSING | Shadow hooks it, we don't | port it, or document why not |
| HEROES-ONLY | Shadow has it but never calls it | review: does it touch host-replaced state? |
| UNMATCHED | no Shadow counterpart | review the same way |
| AS-SHADOW | both games run it unhooked | low risk |
| HOOKED | replaced | fine |

Also: **Shadow's `patches/` with hooks in shared code**, meaning functions that match exactly. Excluding `patches/` also dropped runtime-safety fixes, not just gameplay. Review each.

### Results (2026-11-29)
- **Heap:** `RtlDestroyHeap` (crash 7) and `RtlSizeHeap` (found before it crashed) were hooked. `HeapCreate`, `GetProcessHeap` and the alloc/free wrappers only reach hooked functions.
- **XAPI drives:** `TryOpenVolume`, `MapLetterToDirectory`, `XMountUtilityDrive` and the T:/U: mapping (`0x279D56`) were ported as success stubs, like Shadow's. They're what called our `IoCreateDevice` stub.
  - **Lesson:** hooks that belong together must be ported together. Porting 3 of the 4 made the game reach the 4th unhooked, and it crashed earlier than before.
- **Thread safety:** the original Xbox has one core; the recomp runs threads in parallel. Ported Shadow's locks for:
  - RW frame dirty list
  - RW camera begin/end
  - RW world camera begin/end
  - Sofdec movie player (+ null checks)
  - the null-world check (Heroes RW global `0x6337A4`)
- **Textures:** the RW max-anisotropy write is dropped (Shadow `sub_309F90` → Heroes `0x2ED370`); it otherwise binds null textures.
- **Not ported, with reasons:**
  - the texture-dictionary race fix: needs Shadow's `GetCurrentDictionaryThread` mid-function hook and two RW data addresses. Port if texture-dictionary crashes appear.
  - Shadow's debug-print stubs, `RwSetTextureName` debugging, `RwTextureRead` pass-through, the frustum-test log
  - widescreen (Phase 4)
  - `shadow.one` textures (Shadow content)
- **Still to review:** UNMATCHED entry points in D3D (17), DSOUND (11), the RW glue areas `0x2B2000`–`0x2B7000` / `0x323000`–`0x324000` (42) and XPP (5).
  - XAPI file functions are fine: the host's `XCreateFile` returns kernel `FileHandle` objects that its `Nt*` file imports understand.
  - The C runtime helpers (`sprintf`, string and memory functions) don't touch replaced state.

## 3. After a crash
- `python -I tools/xbe_tools/minidump.py <dmp> out/build/heroes-local/HeroesRecomp/HeroesRecomp.exe` shows the backtrace with names and lines.
  - If it jumped to address 0, `rax` holds the missing guest function. The tool says so.
  - Then add that kind of finding to this audit, so the rest of its kind is found too.
- `run.log`: run with `*> run.log` (logs to a file since the upstream logger fix).
