# Persona (PSP) recomp — research notes

Source: a dump of the retail disc, `Shin Megami Tensei - Persona.iso`.

## The disc

| Field | Value |
|---|---|
| Disc ID | ULUS-10432 (North America), disc version 1.00 |
| Title / publisher | Persona / ATLUS |
| Required firmware | 5.55 |
| Size | 820,740,096 bytes, 257 files |
| Build date | 2009-07-20 (executable) |

### Code

- `PSP_GAME/SYSDIR/EBOOT.BIN` (3,836,464 bytes) is the only game code. It is a `~PSP`
  encrypted module named `pspsys`, version 1.1, 2 segments, user mode, not compressed.
  The decrypted ELF is 0x3A88E0 = 3,836,128 bytes.
- `BOOT.BIN` is the same size as the decrypted ELF, but every byte is zero. The game
  ships no plain copy, so `EBOOT.BIN` has to be decrypted first.
- There are no `.prx` modules in `USRDIR`. All game logic is in one executable, which
  is the simplest case for a recomp.
- `SYSDIR/UPDATE/` is a firmware updater. Ignore it.

### Data (read at run time by the game's own code, so the recomp does not need to parse it)

- `USRDIR/pack/**` — Atlus pack archives. Two header styles seen:
  - `E0.BIN`, `MES_ALL.BIN`: a table of (start, end) u32 offset pairs, data aligned to 0x800.
  - `sys.bin`, `talk/*.BIN`: a u32 entry count, then an offset/size table.
- `USRDIR/datapack.bin` — holds GIM textures (`MIG.00.1PSP` magic).
- `USRDIR/sdata/bgm*.at3`, `end_*.at3` — ATRAC3 music (45 tracks). `SE_*.BIN` — sound
  effect banks, which probably go through sceSas.
- `USRDIR/MOVIE/MV*.pmf` — 44 PSMF movies (H.264 + ATRAC3plus), 439 MB, about half the disc.
- `ICON1.PMF` — the XMB preview video. The recomp does not need it.

So the runtime must provide: GE graphics, sceAtrac (ATRAC3), sceSas, sceMpeg/PSMF,
sceIo over the ISO, savedata, and kernel threads.

## Existing PSP static recompilers (survey, 2026-12-02; claims come from READMEs, not run here)

| Project | License | Language | State |
|---|---|---|---|
| [sp00nznet/psprecomp](https://github.com/sp00nznet/psprecomp) | MIT | C11 | Most active (last commit Nov 2026). Recompiler documented in most detail: function discovery, jump tables, delay slots, VFPU with prefixes, NID checks. Runtime is alpha: GE is a software rasterizer only (no clipping/fog/culling), no audio output, ATRAC3/PMF not covered, threading experimental. Reference game: WTF reaches gameplay. |
| [anthonyhfm/psprism](https://github.com/anthonyhfm/psprism) | **GPL-3.0** | C++20 | Strongest host side: D3D11 on Windows, ATRAC3/3+ decoder, 32-voice SAS, sceMpeg via FFmpeg, ISO streaming, savedata UI (Qt). Daxter fully playable on macOS. Recompiler internals not documented. 9 stars. |
| [jessicanataliagta/PSPRecomp](https://github.com/jessicanataliagta/PSPRecomp) | MIT | C++20 | GTA: Vice City Stories profile on DX12. Decryption is left to the user. Little public detail. |
| [zmbkilla/PSP2I_Recomp](https://raw.githubusercontent.com/zmbkilla/PSP2I_Recomp/HEAD/README.md) | — | — | A game port (Phantasy Star Portable 2 Infinity) built on a psprecomp fork. D3D11/OpenGL, SDL3. It shows the psprecomp route can reach a PC build; PMF is not handled. |

Risk to check early: retail EBOOTs are usually ET_EXEC with no relocations, so function
discovery falls back to heuristics (psprecomp reports 70–88% of `.text` reached on such modules).
**Not the case here:** Persona's EBOOT is a PRX with full relocations (see below).

## Community resources for this game

- Fan translation tool chains that already extract/reinsert Persona PSP text:
  [Jose-Chavez96/Traduccion_persona_es](https://github.com/Jose-Chavez96/Traduccion_persona_es),
  [jayss1e/persona1-es](https://github.com/jayss1e/persona1-es),
  [Trypezz/Revelations-Persona-DE](https://github.com/Trypezz/Revelations-Persona-DE).
  Useful later for naming code that touches the message packs.
- A forum post warns the game checks file LBAs, so a repacked ISO can break. That matters
  for mods, not for the recomp, which reads the original ISO.

## The decrypted executable (`ULUS10432_EBOOT.BIN`, dumped with PPSSPP 2026-12-02)

- **PRX (type 0xFFA0), with full section headers and relocations.** This is the best case for a
  recomp: no guessing where code pointers are.
  - `.rel.text`: 79,148 relocations (26,399 R_MIPS_26 jal/j targets, plus HI16/LO16 pairs).
  - `.rel.rodata` + `.rel.data`: 14,135 R_MIPS_32 pointers (jump tables, function pointer tables).
- Module `pspsys` v1.1, gp = 0x000962D0, entry 0x114 (module-relative). Built with GCC 4.0.4
  (allegrex, PSP SDK 2.7.3); some libraries with GCC 3.3.6.
- `.text` is 0x17CE08 bytes = 390,420 instructions. 1,871 distinct `jal` targets and 4,238
  `jr $ra`, so roughly 2,000–4,500 functions. Only 252 non-return `jr` (switch tables/tail calls)
  and 162 `jalr`.
- **No VFPU instructions at all.** FPU is ~9% of code. VFPU is the least finished part of every
  recompiler, so this removes a big risk.
- Memory: `.data` + `.bss` run to 0x3A88E0 + 0x16E94C → ~5.4 MB image. Loaded by PPSSPP at 0x08804000.
- The file has 336 extra bytes after the ELF end (0x3A88E0): leftover non-zero bytes from the
  encrypted buffer. Nothing references them, so ignore them.
- 22 imported libraries, 193 functions:

| Library | Funcs | Needed for |
|---|---|---|
| ThreadManForUser | 30 | threads, semaphores, event flags, delays |
| sceMpeg | 28 | PSMF movies |
| sceSasCore | 27 | sound effects |
| sceAtrac3plus | 14 | `.at3` music |
| IoFileMgrForUser | 14 | file reads from UMD |
| sceGe_user | 10 | graphics display lists |
| sceAudio | 9 | audio output |
| sceUtility | 9 | savedata / dialogs |
| sceDisplay, sceUmdUser, ModuleMgrForUser | 7 each | display, UMD, module loading (sceMpeg/sceAtrac PRXs) |
| SysMemUserForUser | 6 | memory blocks |
| UtilsForUser | 5 | timers, cache, RNG |
| Kernel_Library | 4 | interrupts/critical sections |
| sceCtrl, StdioForUser, InterruptManager | 3 each | input, stdout, vblank handler |
| sceRtc, LoadExecForUser | 2 each | clock, exit |
| scePower, sceImpose, sceSuspendForUser | 1 each | misc |

## First psprecomp run (v0.6.0, 2026-12-02)

Built with VS 2022 Build Tools (x64, Release); all 27 of its tests pass. MSVC warns C4819 on
psprecomp's UTF-8 sources when the system code page is not UTF-8 (e.g. 932, Japanese): the
project's CMake should pass `/utf-8` to avoid misread comments.

- `cover`: 390,018 words in `.text`, **100% decoded**, 0 VFPU, 0 unknown. The opcode histogram is
  normal compiled MIPS (addiu 18%, addu 10%, lw 10%, sw 7%), which also confirms the decryption.
- `funcs`: 6,759 seeds (entry + 2 exports + 6,756 relocation pointers), **15,651 functions**,
  91.7% of `.text` reached, 174 distinct firmware calls, 704 jump tables → 26,748 targets,
  **0 unresolved computed jumps**.
- Problem: `funcs` walks the whole first segment (0x0–0x2634B0) on purpose, to catch code outside
  `.text`. In Persona's module that segment also holds the export table and `.rodata`, so **137
  "functions" at 0x17D464–0x262330 are data**. All of the 183 VFPU and 114 invalid instructions it
  reports are in those. Fix: limit the walk to the executable sections (`.init`, `.text`, `.fini`,
  `.sceStub.text`, i.e. 0x0–0x17D45C), which the section headers give. Needs a psprecomp patch.
- Also reported: 12,936 functions with no `jr $ra` and 2,761 "scattered" (suspect boundaries).
  psprecomp makes every relocation and jump-table target an entry ("over-split is safe"), so many
  of these are interior labels, not real functions. Check after the first emit compiles.

## First emit and compile (2026-12-02)

- `emit --base 0x08804000` (the real load address): 0.5 s, 245 files, 46.5 MB of C, 15,467
  functions + 26,903 interior entries, 174 import thunks. With `--base`, discovery finds 184 fewer
  functions than without it.
- Trap sites: 682 `psp_unimplemented`, no VFPU or syscall traps. **All 238 in real code are
  `break`** (GCC's divide-by-zero guard after `div`), harmless. The other 444 are in the data
  "functions" past 0x0898145C, which nothing calls.
- Full MSVC build (`/utf-8`, generated code at `/W1`): **0 errors**, 72 s, `persona.exe` 12.5 MB.
  It links the whole corpus against the psprecomp runtime and runs `psp_recomp_register()`.
  The 2 warnings are a non-UTF-8 byte in a comment in psprecomp's `ctors.h`.
- Next: load the relocated module image (`allegrexrecomp relocate`), set up memory and HLE,
  call `module_start`, and follow the first unimplemented firmware calls.

## Bring-up log

1. **Boot** (`src/main.c`): load the flat image from `allegrexrecomp relocate` at 0x08804000,
   reserve 0x08C00000–image end in psprecomp's heap (its default heap starts inside the module's `.bss`),
   check `$gp` = 0x08AFD790 (module info gp is relative to the *data* segment, +0x2634C0).
2. **Threads**: inline mode stops at the first cross-thread wait; `PSPRECOMP_REAL_THREADS=ON` is
   required (now the default in the project's CMakeLists). The host keeps calling `psp_threadman_yield()`.
3. **Firmware**: `src/hle_persona.c` adds the 50 non-movie, non-ATRAC calls psprecomp lacked
   (UMD, LwMutex, async I/O, RTC, display, utility dialogs, Sas extras). `docs/imports.md`
   (`tools/import_report.py`) tracks all 193.
4. **Disc I/O** (`src/io_persona.c`): the game reads raw sectors (`disc0:/sce_lbn0x<lba>_size0x<n>`),
   served from the ISO at lba × 2048. The port's host code owns the fd-based I/O calls for this.
5. **Result** (30 s headless): 1.2 MB read, 2,323 vblanks, 32 M GE commands, 0 unimplemented
   calls. The screen shows the autosave notice, waiting for ✕.
6. **Input**: `PERSONA_INPUT="4:cross,18:start"` scripts presses in headless runs and saves the
   screen before each one (`build/shot_NN.ppm`; `tools/ppm2png.py` converts). `seconds = 0`
   opens psprecomp's window (keyboard/XInput) instead.
7. **Movies** (`src/mpeg_persona.c`, skip mode): ring buffer is real and calls the game's read
   callback, so each PSMF file streams to EOF; access units answer "no data" (0x80618001), which
   ends the movie. Before this, unimplemented calls returned 0 and the player spun forever.
8. **Music** (`src/atrac_persona.c`, silent mode): RIFF header parsed for channels/frame size/length,
   decode returns silence and advances the position, tracks loop or end as asked.
9. **Event flags**: `sceKernelReferEventFlagStatus` now reads the real pattern through a
   non-clearing `sceKernelPollEventFlag`. The earlier stub (always empty) made a loop spin.
10. **Result**: autosave notice → ✕ → intro movie (skipped) → **title screen** ("PRESS ANY
    BUTTON") → Start → menu transition. 0 unimplemented calls; all 193 imports are now registered.
11. **Utility dialogs**: savedata and message dialogs now follow the firmware lifecycle
    (INIT → VISIBLE → QUIT → FINISHED → NONE after shutdown). Reporting FINISHED as 3 stalled the
    main menu. Savedata answers "no data"; message dialogs answer "Yes".
12. **Result** (90 s headless, Up/✕ pairs): main menu → NEW GAME → difficulty select → disclaimer
    → opening scenes → **in-game field, "1F Empty Classroom"**, with characters and the moon-phase
    HUD. 44 MB read from the disc, 0 unimplemented calls.
13. **Vblank interrupt**: psprecomp's intrman runs every enabled sub-interrupt handler at every
    wait point. Persona's intr-30 handler (sets an event flag) ran 1.75 M times in 95 s, with
    1.8 M thread switches. Tying it to the game's vblank waits stalled loading, because threads
    wait on that flag while nothing is drawn. `src/hle_persona.c` now registers the handler
    behind a gate at a host-only address that passes once per 1/59.94 s of host time:
    1,142 calls and 56 k switches in the same run, and the opening dialogue plays.
14. **Savedata** (`src/savedata_persona.c`): Persona uses AUTOLOAD/AUTOSAVE (mode 0/1) for its
    system file (`ULUS10432` + `SYSI`, 524 bytes) and LISTLOAD/LISTSAVE (4/5) for slots
    `0000`.. (19,336 bytes), all in `PERSONA.SAV`. Saves are plain files at
    `<root>/ms/PSP/SAVEDATA/<game><save>/PERSONA.SAV`, written to a temporary file and renamed
    over the old one. A missing file answers "no data".
15. **Music and sound**:
    - The 45 `.at3` tracks are ATRAC3+ (tag 0xFFFE), stereo, 44.1 kHz, 376-byte frames.
      `src/atrac_persona.c` decodes them with FFmpeg's decoder as extracted by PPSSPP
      (`third_party/at3_standalone`, LGPL-2.1). It uses PPSSPP's sample mapping: decoded
      sample = game sample + 0x170 + fact[1]; loop points come from `smpl`, shifted by
      fact[1] − fact[2].
    - psprecomp's sceAudio paced output but dropped the samples. `src/audio_persona.c` replaces
      it: every channel is mixed into one ring indexed by host time, then played through SDL3
      (waveOut in a build without it) in window mode, or written to a WAV file (`PERSONA_AUDIO_WAV`).
    - Late buffers: a channel's first buffer is placed about 58 ms ahead of the clock, each later one right after
      the one before it. If playback has passed that place, the buffer goes 58 ms ahead again, which leaves a
      gap. The earlier rule did this whenever the place was less than 58 ms ahead; headless runs keep it, so that
      they repeat exactly. In an 80 s run from the game's start through loading a save, the effects channel had
      72 gaps (2.7 s in all) before, 3 (63 ms) after, and none with `PERSONA_AUDIO_LARGE_BUFFER` (151 ms).
    - Volumes: `src/atrac_persona.c` applies the music's and `src/mpeg_persona.c` the movies' as they decode.
      The effects' is applied during mixing, to every buffer that isn't 2048 samples long: music and movie sound
      comes in buffers of 2048, the Sas core's effects in buffers of 256. The master volume scales the finished
      mix. `PERSONA_ECHO=0` replaces the reverb with a `psp_sas_set_effect` function that adds nothing.
    - The sound effects are VAG samples played by psprecomp's Sas core
      (`external/psprecomp/src/hle/sascore.c`). A trace from the title screen into a battle has 48
      effects played, 31 of them at 8 to 12 kHz.
      - Mixer: it interpolates between samples. Its envelope heights equal those pspautotests
        captured on a PSP. Its reverb volumes match the captures too, but those only tell whether
        a level is near one or two times the input.
      - Envelope: nearly every effect uses SetSimpleADSR `0x800F` / `0x9FE0`, which holds the voice
        at half height until its data ends or the game releases it. A capture shows the curves and
        rates this pair stands for, but none shows its heights. The half height follows from the
        captured curves and from the decay taking one step before its level is checked.
      - Reverb: the game sets it again before most effects. 25 of the 48 played with an echo.
        - Usual setting: type 6 (echo), dry and wet on, delay 100, feedback 50, effect volume 3000
          of 4096. The echo repeats every 146 ms, each time at about 40% of the last.
        - Four of the 25, in the dungeon just before the battle: delay 50, feedback 100, effect
          volume 1024. The echo repeats every 73 ms, each time at about 79% of the last.
        - Eleven effects in the battle: reverb off (type -1, wet off).
        - The other twelve: the usual setting, but with nothing sent to the reverb.
        - No PSP capture varies the delay or feedback. Their scale is assumed to be that of the
          PlayStation's sound library, and the times and percentages above rest on that.
    - Check: a 40 s headless capture of the intro and title has sound from 7 s on, peaks at
      ~11.6 k, and crosses zero 0.03–0.05 of the time (tonal, not decoder noise).
16. **Movies** (`src/mpeg_persona.c`, with `-DFFMPEG_DIR`): the 45 PMFs are MPEG-PS in 2048-byte
    packs, with H.264 video (0xE0) and ATRAC3+ audio (private stream 1, frames with a 0x0FD0
    header).
    - **Data path.** Each RingbufferPut is copied out to a host buffer, and a small demuxer walks
      it pack by pack.
    - **Video.** FFmpeg's H.264 parser cuts access units. The game uses the YCbCr path:
      AvcDecodeYCbCr decodes to a host RGBA image, and AvcCsc copies a range out as ABGR8888.
    - **Audio.** Uses the same ATRAC3+ decoder as the music. Timestamps come from the PES headers.
    - **The ring buffer must report its fill level.** Put adds to packetsAvail, demuxing a pack
      removes one, and AvailableSize returns the free space. When the ring always read as empty,
      the game streamed the whole file and ended the movie without asking for a single frame.
      That is also why skip mode worked.
    - **A parser bug.** FFmpeg's H.264 parser hands back a finished frame with 0 bytes used when
      an access unit starts exactly at a PES boundary. Treating that as "done" dropped a payload
      every ~55 frames. The fix was checked by diffing the port's access units against
      `ffmpeg -c copy -f h264` output: identical.
    - **Result:** the intro movie plays with 0 decoder errors, and its audio runs from 6 s on.
    - The FFmpeg used is PPSSPP's prebuilt LGPL one (3.0, avcodec 57.24), hence
      `avcodec_decode_video2`. Without it, the skip mode is kept.
17. **System dialogs** (`src/overlay_persona.c`): on a PSP the firmware draws the save list
    and message boxes over a game that stops rendering. The port's is a panel rendered with a
    built-in 5×7 pixel font (item 30) and painted into each frame the game flips to
    (`sceDisplaySetFrameBuf`) and into the current one at every dialog update. Input is read
    through `sceCtrlReadBufferPositive`, edge-triggered from when the dialog opened.
    - **Message dialog**: Yes/No/OK/Back with PPSSPP's semantics (buttonPressed Yes 1, No 2,
      Back 3 for V3 or V2 with Yes/No, else 0; `DEFAULT_NO`; `NOCANCEL`; `buttonSwap` picks
      which of ✕/○ confirms). Persona passes size 708 (V3) and options 0x111.
    - **Slot picker** (LISTLOAD/LISTSAVE): rows show the save's own title and detail line,
      kept in `PARAM.BIN` (the 0x504-byte sfoParam) beside each save, and its date. The list
      starts where the param's focus field (0x5C8) says, with the firmware's nine modes; Persona
      passes 0, the slot named in saveName, and names "0000" whatever was used last, so both lists
      open on slot 1, as on a PSP. Loading lists only used slots; saving asks before overwriting.
      After a choice, "Saving…" or "Loading…" stays up for 60 dialog updates (about a second),
      then "Save completed." or "Load completed." until a button is pressed. Back answers
      result 1. The hints name the PSP's buttons (✕, ○); the font also carries △, □, curly
      quotes, dashes, the ellipsis, × and é.
    - A dialog stays VISIBLE until answered, then reports VISIBLE once more and QUIT.
    - **Result**: Main menu → LOAD GAME with no saves shows "There is no save data.", then the
      game's own "Cancel load?" (Yes/No, on No); No reopens the list. `ctest` drives the picker
      and the message dialog with button presses. `PERSONA_TRACE_DIALOG` logs each message.
18. **First play session** (window mode, driven by keyboard): new game on Beginner → opening
    in the classroom → anime cutscenes (movies end and hand back cleanly) → name entry →
    Infirmary (free roam) → St. Hermelin 1F (first-person corridor).
    - **Saving**: the Agastya Tree in the Infirmary saves with LISTSAVE through the port's picker
      (slot `0000`); System → Load Data lists it and loads it back. Persona's sfoParam detail
      is "name Lv / place / play time difficulty"; rows now show those lines and the date.
    - **Suspend**: System → Suspend Game writes `CNTI` (mode 3 SAVE) and `SYSI`; CONTINUE
      loads it (mode 2) and deletes it with mode 9, AUTODELETE, now implemented (also 10).
    - **Play time stayed 0:00.** The port's `sceRtcGetTick` treated its first argument as the output
      and wrote the current time over the game's date struct; it takes (date, &tick) and
      converts the date. Fixed; the clock advances (0:01 after a minute).
19. **Frame-by-frame capture** (2026-12-03). The window showed lines across the screen during
    fades and black boxes around sprites (the Agastya Tree). Scripts, captures and GE traces now
    count presented frames instead of wall time, so runs repeat exactly (running.md: Scripted runs). Load
    Data from the title reaches the Infirmary at frame ~3565 with
    `PERSONA_INPUT="35:start,44:cross,50:cross,54:cross"`.
    - **Seams**: screens are drawn as tiles of triangle strips, and the rasterizer took every
      pixel on a triangle's edges, so shared edges were drawn twice. Blended, that showed as
      lines along x≈238 and y≈130/197 in every fade. Coverage now uses the pixel centre and a
      top-left rule.
    - **Black boxes**: sprites blend with `DF 000052` (src × srcA + dst × (1 − dstA)). On the
      PSP the framebuffer's alpha byte is the stencil, which draws leave alone while the stencil
      test is off; after the clear it stays 0. psprecomp wrote the source alpha, so behind an
      opaque background dstA = 255 and transparent texels came out black. Draws now keep it.
    - **Broken frames when something new appears** (first frame of a dialogue: room from the
      frame before, no text box, garbled place label, draws reading all-zero vertices). Persona
      starts each frame's list and moves its stall in the uncached mirror (0x48BAAFD0) and
      JUMPs into the cached one (0x08BA....). psprecomp compared the raw addresses, never met
      the stall, and ran on into commands and vertices left from an older frame. The stall is
      now compared through the mirrors; the list advances in ~60 steps a frame as the CPU
      writes it.
    - All three fixes are in psprecomp, on the fork's `persona` branch, with tests.
    - `tools/odd_frames.py` collapses repeated frames and flags pictures far from both
      neighbours (it finds the dialogue glitch above); `tools/contact_sheet.py` tiles captures
      into one PNG. After the fixes, 3,051 frames (dialogue, examining, walking, camera turns)
      have no outliers.
    - Each picture shows up in two flips, alternating between the two framebuffers at VRAM
      0x000000 and 0x088000. This is not 30 fps: the game sets the display buffer twice per
      frame (item 33).
20. **Hospital to the first battle, headless** (2026-12-03). From a suspend save on Mikage
    Hospital 3F, CONTINUE works headless: the title is "press any button", then NEW GAME /
    LOAD GAME / CONTINUE, and CONTINUE asks "Continue from a suspend save?".
    - Room 302 opens only after talking to the NPCs on that floor.
    - The room scene, the anime cutscene (movie), the 2F Lobby and the first, scripted battle
      all run headless. The battle renders the grid floor, background, Persona summons and
      effects, and the Result and level-up screens.
    - Captured frame by frame: 4,901 frames, about game seconds 333–413. `tools/odd_frames.py`
      finds no one-picture glitches.
    - **Scripting first person**: holding a direction turns twice for a press of about 0.15 s,
      and holding forward at a dead end turns the party around. Scripts tap turns for about
      0.1 s (`left/0.1`).
    - In the action phase the party members other than the actor draw as black silhouettes.
      PPSSPP draws them the same way (item 21), so this is the game's own effect.
21. **Comparing with PPSSPP** (2026-12-03). The original game runs in PPSSPP under a script,
    and its frames are scored against the port's (running.md: Comparing with PPSSPP).
    - PPSSPP loads the EBOOT at the same base, 0x08804000, so guest addresses are the same in
      both. `tools/ppsspp_capture.py` breaks on the game's `sceDisplaySetFrameBuf` import stub
      (0x0898117C, module base 0x08804000 + 0x17D17C). It counts flips there, sends the
      scripted buttons and reads each frame from VRAM.
    - The port's saves load in PPSSPP when given a `PARAM.SFO` without `SAVEDATA_PARAMS`, which
      PPSSPP reads as unencrypted (`tools/save_to_ppsspp.py`).
    - PPSSPP's debugger: the headless build never initialises Winsock on Windows, so its
      `--debugger` cannot listen. The GUI build serves it with `RemoteDebuggerOnStartup`.
      While its web server runs, PPSSPP reports the local address and port to
      report.ppsspp.org every 9 minutes (`RegisterServer` in `Core/WebServer.cpp`).
    - Boot to the title: frame numbers match, and frames score 0.9997–1.0000.
    - PPSSPP emulates the UMD's read speed and the port reads instantly, so loads take longer
      in PPSSPP. From the hospital suspend save the first battle starts about 2,516 frames
      later than in the port. Scripts timed for the port need later presses in PPSSPP.
    - First battle, matched by content: action frames score 0.980–0.993. The silhouettes
      match. The remaining differences were animation phase and texture filtering: PPSSPP
      filtered the sprites bilinearly, the port's were point-sampled (fixed in item 22).
    - PPSSPP has a Persona-specific hook, `persona1_download_frame` (EBOOT 0x0886665C, i.e.
      module base 0x08804000 + 0x6265C). The game reads finished frames back from VRAM
      0x000000/0x088000, which a hardware renderer must first copy down. The port and the
      software renderer have them in memory already.
22. **Bilinear texture filtering** (2026-12-03). psprecomp decodes TFLT (GE command 0xC6):
    bit 0 picks linear minification, bit 8 linear magnification (mipmap levels are not modelled).
    - Each triangle or sprite picks the minify filter when one pixel steps 1.0625 texels or
      more along x (du/dx) or y (dv/dy). These are the axes and 1/16 steps of PPSSPP's
      `CalculateSamplingParams`. PPSSPP chooses per pixel; the port chooses per primitive, and the
      TEXLEVEL bias (0xC8) is not decoded.
    - A bilinear sample blends the four texels around (u − 0.5, v − 0.5) in 1/16 steps, as
      PPSSPP's `SampleLinearLevel` does. At 1:1 it lands on texel centres and equals the
      nearest texel, so 2D UI is unchanged.
    - Against PPSSPP, the first battle's matching frames went from 0.987–0.993 to
      0.9989–1.0000.
    - Headless runs are not exactly repeatable: one run reached the 2F Lobby about 370 frames
      earlier than the others, and its battle took different turns. The game reads the host's
      clock somewhere (items 23–24).
23. **A fixed clock for headless runs** (2026-12-03). In headless mode every clock the game
    reads follows virtual time (advanced by waits, see psprecomp's threadman.c), starting
    from a fixed date, 2008-01-01 00:00 UTC (`psp_clock_set_fixed`). Window mode keeps the
    host's clock.
    - The main leak was audio. `sceAudioOutputBlocking` waited for the host's real clock,
      and each wait yields 1 ms of virtual time. So host speed decided how much game time
      passed per audio buffer. Headless, the audio clock (`now_frames` in
      `src/audio_persona.c`) is now virtual time.
    - Also fixed under the fixed clock:
      - the epoch of `sceKernelGetSystemTime`, which was the host's time at reset;
      - `sceKernelLibcTime`, `LibcGettimeofday` and `LibcClock`, which used host time;
      - `sceRtcGetCurrentClockLocalTime`, which used the local wall clock;
      - the vblank gate in `src/hle_persona.c`. It paces Persona's vblank sub-interrupt
        (interrupt 30), whose handler sets the event flag other threads wait on.
    - Runs are still not repeatable. Four identical hospital-to-battle runs were compared in
      two pairs, one screenshot per game second: one pair with the vblank gate on host time,
      one with it on virtual time. Only 64 and 55 of about 450 seconds were identical. The
      mean score was 0.69 (host time) and 0.75 (virtual time); in the battle, 0.31–0.57 and
      about 0.97. The gate stays on virtual time. A first pair that matched from the 2F Lobby
      through the battle was luck. The remaining cause was thread order, fixed in item 24.
    - Headless runs got faster: about 26,000–30,000 frames in 300 s, from about 25,000.
24. **A fixed thread order for headless runs** (2026-12-03). With the fixed clock, psprecomp no
    longer leaves the next thread to the host's scheduler (`sched_next` in psprecomp's
    `src/hle/threadman.c`, documented in its `docs/THREADING.md`).
    - The thread that parks picks the next one: of the threads that can run (started and never
      run, woken, or past the end of their park), the best PSP priority, then the one run least
      recently. The boot thread goes last. The CPU is handed over directly, with no waits in
      host time.
    - When no thread can run, virtual time jumps to the earliest end of a park. Time passes
      once for all threads, as on one PSP core, instead of once per park.
    - psprecomp's own `sceAudioOutputBlocking` pacing follows virtual time under the fixed
      clock too.
    - It is still cooperative, not preemptive: a woken thread of higher priority waits for the
      running thread's next park. Window mode keeps the host's order and clock.
    - Results: two 300 s hospital-to-battle runs from the room-302 suspend save (CONTINUE, then
      ✕ every 3 s) matched in all 479 one-per-second screenshots, through the first battle. Two
      150 s new-game openings matched in all 157. Before (item 23) such pairs matched in only
      55–64 of about 450 seconds.
    - Headless runs got faster again: 28,700–30,900 frames in 300 s, from 25,700 for the same
      script.
    - Tests: psprecomp's `test_scheduler` runs its lifecycle stress in both orders and checks
      the turns and virtual times of three threads of two priorities.
25. **Each thread's `$k0` area** (2026-12-03). The game's libc keeps a per-thread `reent`
    pointer at `$k0` + 4: `user_main` stores it at EBOOT 0x088042F8 (module base 0x08804000),
    and `_getmodreent` reads it back. psprecomp started every thread with `$k0` = 0, so the
    store went to address 0x00000004 and libc printed "no reent structure".
    - A started thread now gets the kernel's per-thread area, as in PPSSPP: the top 0x100
      bytes of its stack, zeroed, with the thread id at +0xC0, the stack base at +0xC8 and
      0xFFFFFFFF at +0xF8 and +0xFC. `$k0` points at it, and `$sp` starts below it.
    - The message and the bad write are gone. The hospital-to-battle run is otherwise
      unchanged: all 214 screenshots up to the level-up screen match the earlier build.
26. **Near-plane clipping** (2026-12-03). First-person corridor views in Mikage Hospital had
    black blocks at the bottom left of the screen.
    - Cause: the walls and floor beside the camera are triangle strips with some vertices behind
      the eye. psprecomp had no near-plane clipping and dropped every triangle with such a
      vertex, so the parts in front of the eye were lost too. The GE trace
      (`PERSONA_TRACE_FRAMES`) hid this: it printed stale screen coordinates for vertices behind
      the eye. It now prints "behind the eye" for them.
    - Fix (`draw_clipped` in psprecomp's `src/hle/ge.c`): a triangle, strip or fan with a vertex
      behind the eye is cut at the near plane, z >= -w in clip space (the rule PPSSPP's software
      renderer uses), and the part in front is drawn as one or two triangles. Colours and
      texture coordinates are interpolated in clip space. Primitives with no vertex behind the
      eye draw exactly as before.
    - Test: psprecomp's `test_near_clip` (`tests/test_raster.c`) draws a floor triangle that
      runs from in front of the eye to behind it, and checks that the part in front draws out to
      the cut edges and no further.
    - A replay of a live session to a 2F corridor frame that showed the blocks (frame 58449)
      now draws the wall and floor there. Of the whole frame, only 1,720 pixels changed, all
      inside the old black area (x 0–91, y 224–271). The replay's presses landed on the same
      frames as before.
27. **A stall report for headless runs** (2026-12-04). One headless run froze: one host core
    busy, no new frames. A guest thread that loops without a syscall never hands the CPU back,
    so the main loop could not report anything.
    - `stall_watch` in `src/main.c` (Windows only) is a host thread that counts presented
      frames once a second. After 30 s with none it prints the last loop branch
      (`psp_trace_loop_addr`), the recent function trace (`psp_trace_dump`) and the threads
      (`psp_threadman_dump`), then exits with code 4.
    - The loop branch and trace are only recorded when the generated code is built with
      psprecomp's `PSPRECOMP_TRACE`: the CMake option `-DPERSONA_TRACE=ON` sets it. That build
      is slower, so it goes in its own build folder (e.g. `build/game-trace`).
    - The freeze itself is an open issue below.
28. **Live runs lost their shots after 256** (2026-12-04). A second "frozen" live run kept one
    host core busy and stopped answering after its 256th `shot`, but the stall report never
    fired. Reading the running process showed why: the frame counter was still rising (about
    110 frames a second); only the captures had stopped. The live runner kept every `shot` ever
    asked for in a 256-entry array and dropped the rest without a word, so the steering script
    waited for a picture that never came. Live presses had the same kind of limit (4,096).
    - Shots now wait in a ring: only shots not yet taken use a slot, so a session can take any
      number. A `shot` that finds 256 already waiting is logged as ignored.
    - The press table holds 65,536 entries, so a long session's press log still replays whole,
      and a press that does not fit is logged as ignored too.
    - Checked with a headless run that asked for 200 shots, then 200 more once those were
      taken: 400 captures (`live_000` to `live_399`), none ignored.
29. **Reading game state from memory** (2026-12-04). Steering a live run from screenshots took
    about 21 s per round trip (read a screenshot, choose the next press), and random battles took
    many of those. Reading state from memory instead, and turning random battles off, cuts both. The
    addresses below are absolute guest addresses with Persona's module at 0x08804000.
    - New live entries (`src/main.c`): `peek ADDR [LEN]` logs up to 256 bytes; `poke ADDR VALUE
      [SIZE]` writes 1, 2 or 4 bytes once; `hold` writes them again every frame until `unhold`;
      `hold *PTR+OFF` writes at OFF past the address stored at PTR and skips frames where that is
      null. `watch ADDR` (psprecomp's `psp_mem_watch_write`) logs the next 8 writes with the
      return sites of the guest calls in flight; `watchread ADDR` logs each function that reads it,
      up to 16 (the function is only named in a `-DPERSONA_TRACE=ON` build). `dump PATH` saves
      the 32 MB of RAM from 0x08000000. These entries queue with presses and shots and share the
      shots' 256-entry ring; while it is full the file is not read further, so a long replay
      drops no entry (a shot that found it full used to be ignored). Each is logged with its time, and a line starting `@<at> ` runs at
      that game time, so a log rewritten that way (`tools/live.py replay`) replays the session.
    - `PERSONA_SAVE_ROOT=<dir>` gives a run its own saves. `tools/live.py` starts a run on a copy
      of saves and wraps the entries (running.md, "Scripted runs"). `tools/host_threads.py <pid>` samples
      the instruction pointer of each host thread of a running game (Windows), to see where a hang
      spins.
    - Public CWCheat codes for the game are only partly usable in a static recompilation. Codes
      that write to instruction addresses do nothing, since the code runs as compiled C; only data
      addresses work. The public labels for the party record also swap HP and max HP.
    - Party record: 0x08CC51F8, 0x80 bytes per character, with u32 HP, max HP, SP and max SP at
      +0, +4, +8 and +0xC (checked against the screen). The word at 0x08A5DDD0 holds the pointer
      0x08CC51F8. Money is a u32 at 0x08CC6200.
    - Battle records: 0x08D03DC8, 0x118 bytes per slot, with the same four u32s. Slots 0–4 are the
      party and enemies follow (slot 5 = 0x08D04340). They are zero after a load until a battle
      starts. A `poke` of an enemy's HP took effect.
    - The chosen enemy group is a halfword at 0x08CC95A0 (0x08CC51F8 + 0x43A8), stored by both
      paths below. A `watch` on it led to them.
    - City-map random battles (function 0x08849974): the struct whose address is stored at
      0x08B93D28 (0x08B93D2C) adds the distance walked to a float at +0xD0 (total at +0xD4). When
      it reaches the float at 0x08A5DBF8 (30.0, read only by the instruction at 0x08849B8C), 30 is
      subtracted and the game rolls for a battle. Holding that float at 1e30 (0x7149F2CA) stops
      city battles; tested.
    - Dungeon random battles (function 0x0885CA28): the byte at +0x38 of the struct whose address
      is stored at 0x08CCBD5C counts steps down (decrement at 0x0885CED0). At 0 the game rolls
      `rand()` against a rate table at 0x08A96300; on a battle it resets the count from a table at
      0x08A92AFC, indexed by the struct's halfword at +0x24. The pointer is null outside dungeons.
      `hold *0x08CCBD5C+0x38 9 1` keeps the count from reaching 0; tested on B1F of the
      Underground Passage, where the count stayed at 9 and no battle came over 40-odd steps.
      The same struct holds the party's cell and facing: x at +0x2A, y at +0x2C (bytes, y grows
      southward), facing at +0x30 (0-3 = N, E, S, W).
    - `tools/live.py noencounters` sets both holds and `encounters` removes them; `state` reads
      the party records, and in a dungeon the area, cell and facing; `heal` fills HP and SP.
    - The dungeon floor, from the movement code at 0x08856724: the word at 0x08CD46CC points to
      24×24 u16 tile ids, row by row (index y × 24 + x); the word at 0x08CD560C points to 12-byte
      tile records. A move into tile id 0, or into a tile whose flags (u16 at +10) are negative,
      is refused, so 0x8000 marks a wall. Other flags seen on B1F of the Underground Passage:
      0x4000 on the two switch cells, 0x800 on the stairs room, 0x400 on doors.
    - Explored cells (0x0884C3DC sets them): one bit per cell at 0x08CC689C, 72 bytes per floor,
      3 bytes per row, high bit first. The floor's index is the byte at 0x08A92AD4 + the struct's
      halfword at +0x46, plus its halfword at +0x48 (17 on that floor).
    - `tools/live.py map` prints the floor: walls, explored and unexplored floor, switches,
      stairs, doors and the party with its facing. On that floor it matched every cell walked by hand.
30. **A freeze while drawing the save list** (2026-12-04). Two headless runs of the same
    boot-and-load script stopped presenting frames, at frames 2091 and 2495, with `user_main`
    holding the CPU. Their logs match a good run's line for line up to the freeze, so the game
    itself was not the difference: the thread order and clock are fixed (item 24), disc reads
    are synchronous and FFmpeg decodes on one thread. Frame 2091 is the last before the save
    list's panel first appears, and frame 2495 the one after a down press, which redraws it:
    both freezes came while the panel's text was being drawn with Windows GDI (Segoe UI,
    `DrawTextW`) on the game's thread. After the stall report ended the process, it stayed alive
    for minutes, as a process does with a thread stuck in a system call. Both runs came while the
    host was busy with other disk work; 45 later runs, quiet or sampled, never froze, so no host
    stack was captured, and the blocking call inside GDI (likely the font cache) is inferred.
    - Fix: the panel no longer uses GDI. `src/overlay_persona.c` carries a 5×7 pixel font for
      ASCII, written out as `#` and `.` in the source, drawn cropped to each glyph's width;
      anything else draws as `?`. Messages wrap at spaces, rows end in "..." when too wide. The
      panel now has text on every platform. `tests/test_savedata.c` checks that a long message
      wraps inside the panel.
    - `tools/live.py start` now refuses to start while another run still holds `build/live.log`,
      before it touches that run's saves.
31. **Comparing by game state** (2026-12-05). Comparing frame by frame (item 21) stops working
    after the first load. Loads take a different time in each (PPSSPP draws the firmware's save
    dialogs and emulates the UMD's speed), so frame numbers drift apart, and a press that falls
    during a load is dropped on one side only.
    - Method: one script runs on both sides (`tools/scene_compare.py`, running.md: Comparing with
      PPSSPP) and settles before each press and picture. New live entries in `src/main.c`:
      `settle` waits until 30 presented frames in a row hash the same, `until` until a memory
      word holds a value, `ignore` leaves a box out of the hash, `peek *PTR+OFF` reads through a
      pointer, and `PERSONA_LIVE_SHOTS` gives a run its own shot folder. On the PPSSPP side the
      tool plays the same entries at each flip.
    - One-colour and nearly black frames never count towards a settle: they are a load, or a
      dialog fading in, which held at brightness 0-3 for 30 frames. PPSSPP's alpha varies on
      black, so only RGB is hashed. The HUD's turning moon (box 448 0 32 32) always moves, so
      scenes leave it out. Where nothing holds still (the title screen, the Agastya Tree scene,
      rooms with animated backgrounds) scenes use fixed waits instead.
    - After each picture both sides read the state words: party HP and SP (0x08CC51F8), money
      (0x08CC6200) and the dungeon area, cell and facing (through the pointer at 0x08CCBD5C),
      all absolute addresses with the module at 0x08804000 (item 29). A run that went somewhere
      else shows as a state difference, not only as a low score.
    - Load flows: a slot load takes the same three ✕ presses on both (port: list, Yes; PPSSPP:
      list, "Load completed"). CONTINUE needs two more ✕ in PPSSPP only ("Load this data?" Yes,
      "Load completed"). The game's "Deleting suspend data" screen holds still for about 15 s,
      so scenes wait past it rather than settle on it.
    - Result (2026-12-05): 21 scenes (10 slot saves from St. Hermelin 1F to SEBEC 1F, 10 suspend
      saves and the title), 78 picture pairs. Mean score 0.985, lowest 0.931; the game state was
      the same on both sides in every pair. Title screens score 1.000.
    - Differences found, all in psprecomp's software renderer (`external/psprecomp/src/render.c`):
      - Texture coordinates are interpolated affinely in screen space (`sw_tri`); the PSP's are
        perspective-correct. The ceiling light strip on Mikage Hospital 3F zig-zags in the port
        and is straight in PPSSPP. This is likely also behind the SEBEC marble walls scoring 0.93.
        Fixed in item 32.
      - Points and lines are not drawn (`sw_draw`): the outline boxes around items in the field
        menu are missing, so every field menu scores 0.987. Fixed in item 32.
      - No dithering: PPSSPP shows the GE's ordered dither pattern on 3D walls, the port's are
        smooth. The file's header lists stencil, fog, dithering, colour test and logic ops as not
        implemented. Dithering and fog added in item 36.
      - The minify or magnify filter is chosen once per primitive and no mip levels are used
        (`tex_linear`); PPSSPP chooses per pixel.
    - Underground Passage B1F after a turn: PPSSPP shows a SEBEC-logo poster on the near-left
      wall that the port draws as a plain dark wall. Fixed by the perspective correction in
      item 32 (affine u and v ran the texture off the wall).
    - The other differences are animation phase (clouds, idle characters, the blinking colon of
      the clock) and one-pixel edges.
    - Not a difference: the SEBEC doors and the elevator's outer doors, with a dark navy lower
      half, look the same in PPSSPP.
32. **Perspective-correct textures, lines and points** (2026-12-05). Two of the renderer
    differences from item 31, fixed in psprecomp's software renderer (`external/psprecomp`).
    - Texture coordinates: `project()` in `src/hle/ge.c` now keeps each transformed vertex's
      clip-space w (`psp_vertex.w`, 0 in through mode). `sw_tri` in `src/render.c` interpolates
      u/w, v/w and 1/w on screen, as the GE does; colour and depth stay screen-linear. Through
      mode, and triangles whose three w are equal, keep the old affine sum, bit for bit.
    - Lines and line strips: `sw_line` takes max(|dx|, |dy|) steps and leaves out the end
      pixel, so a strip draws each joint once. A line running left or up starts one pixel back.
      Gouraud shading interpolates the colour, flat shading takes the second vertex's colour.
      Depth is linear; u and v are perspective-correct when both vertices are transformed. The
      rule matches PPSSPP's software renderer. A point is one pixel in its vertex's colour.
    - Vertices just in front of the eye project billions of pixels away. `ge.c` holds screen
      positions within +-2^28 (a float to int conversion out of range is undefined), and the
      edge functions subtract in 64 bits, so a far triangle fills the right pixels.
    - Tests: `test_perspective_texture` and `test_lines_and_points` in
      `external/psprecomp/tests/test_raster.c`.
    - Still not done: subpixel vertex positions (x and y are whole pixels; done in item 35), dithering and fog
      (done in item 36), colour test, logic ops, stencil, and the per-pixel mip and filter choice.
    - Re-compared on the item 31 scenes: mean 0.985 to 0.989, minimum 0.931 to 0.934, no pair
      lower. Field menus 0.987 to 0.992, "question" dialogs 0.991 to 0.998, Mikage Hospital 3F
      0.966 to 0.988 (the ceiling strip is straight), Underground Passage B1F after a turn 0.958
      to 0.991 (the poster is back). What is left there is mostly one-pixel edges.
33. **Frame loop, VRAM use and matrices** (2026-12-05). What a hardware renderer and a
    higher frame rate would have to deal with, measured on the item 31 scenes and one battle.
    - Frame step 0x08804EF0(n) (module base 0x08804000 + 0xEF0): one game frame (0x088045F8),
      then n-1 more vblanks without new game logic. 235 of its 262 static callers pass n = 0;
      literal values elsewhere are 2 (0x088B6FF0), 8 (0x0883D770), 10 and 60 (0x088B646C,
      0x088B64CC). In the hospital, a dungeon and the title every call at run time passed n = 0.
    - Begin frame 0x08805594: picks the draw buffer by the parity of the frame counter
      (0x08AF5804), sets up the GE (depth buffer at VRAM 0x110000, viewport 480x272) and calls
      `sceDisplaySetFrameBuf` with the current buffer (sync 1). End frame 0x08805824:
      `sceGuSync`, `sceDisplayWaitVblankCB`, `sceGuSwapBuffers` (a second `SetFrameBuf`,
      sync 0), counter += 1, `sceDisplayGetVcount`. It stores the vblanks the frame took at
      0x08A6750C and CPU/GE load (percent of a vblank) at 0x08AF5814/0x08AF5810. Nothing
      reads 0x08A6750C (read watch): it is a meter, not a time step.
    - So the logic is fixed-step, one update per frame, and the game aims for 60 fps. In
      PPSSPP at real time the intro and title run at 60 frames a second and the Mikage
      Hospital field at 40 (standing and walking), sampled from the frame counter. The port
      then ran the field at about 60 frames per second of emulated time (game frame counter against
      the virtual clock, not script time), up to 1.5 times as fast as PPSSPP. Item 46 (2026-12-06)
      measures the port at 40 there, the same as PPSSPP. Walking speed in the city is per update
      (item 29).
    - VRAM: two 8888 framebuffers at 0x000000 and 0x088000 (stride 512), one 16-bit depth
      buffer at 0x110000. No texture or CLUT is read from VRAM in any scene, so nothing renders
      to a texture. Movies decode to main RAM (0x08D19010 and 0x08DA1010, alternating, 480x272,
      stride 512). The system dialogs (item 17) draw into the framebuffer from the host.
    - The CPU touches VRAM in one place: at the start of a battle 0x0886665C copies 0xBF400
      bytes from the displayed buffer (picked by the counter's parity, base from
      `sceGeEdramGetAddr`) to main RAM, for the battle's opening effect. The copy runs past
      the framebuffer into the depth buffer. A renderer that keeps pixels off the CPU has to
      read the buffer back there.
    - Matrices: every WORLD, VIEW and PROJ upload (GE 0x3A-0x3F) comes from one libgu
      routine, 0x0897761C, called only by 0x08976038, called only by the flush loop 0x089749E8
      (four slots, table 0x08B9ECD0, 12 bytes each, dirty flags 0x08B9ED00). The flush runs
      from 0x08974808, which seven draw paths call (0x0884D24C, 0x0884D4EC, 0x0884D76C,
      0x0884DC28, 0x088676AC, 0x08867DA0, 0x08868260). No bone matrices (0x2A/0x2B).
    - Tools: `PSPRECOMP_VRAM_LOG=1` logs each new draw target, depth buffer, VRAM texture or
      CLUT, display buffer, movie destination and, per flip, the guest CPU's reads and writes
      of VRAM, once each with the flip number. `PERSONA_FRAME_LOG=1` (trace build) logs each
      distinct caller of the frame step and of `sceDisplaySetFrameBuf` (running.md: Debugging).
34. **Dungeon walking and turning** (2026-12-05). Measured on B1F of the Underground Passage
    by dumping RAM at every flip during one turn and one step (a deterministic run with `@`
    entries, item 24), then finding the writers with `watch` in a trace build.
    - The dungeon struct (address at 0x08CCBD5C, item 29) holds the camera as two points:
      the eye at +0x00/+0x04/+0x08 and the point looked at at +0x0C/+0x10/+0x14, as floats
      with whole values. The eye stays at height 150. A cell is 300 units; the eye sits 3
      units behind the cell's centre and the target about 120 units ahead of it.
    - Walking (0x08857758): the eye and the target move 30 units per game frame in a straight
      line, so a step takes 10 frames. The new cell (+0x2A/+0x2C) is set when the step starts;
      +0x32 is 1 for it and stays set after it (item 42), and the step countdown (+0x38) drops
      when it ends.
    - Turning (the loop at 0x0885555C in 0x0885548C): +0x34 holds the camera's angle, 1024 for
      90 degrees, a multiple of 1024 at rest (item 42). Each frame adds a fixed amount to it (-126
      for a right turn), then computes sin and cos in double precision, scales them by a constant
      and cuts them to integers, and rebuilds the eye and the target around the cell's centre.
      A turn takes 8 frames, the last one a step of 142 (item 42).
    - Both are loops that draw their own frames: each pass advances the state and calls the
      dungeon draw 0x08854448 (from 0x088556E8 in the turn, 0x08857820 and 0x0885793C in the
      walk). The draw function sets the camera with `sceGumMatrixMode(VIEW)`, identity, one
      call with a constant (0x08973A84, its argument read from 0x08A5DD0C) and
      `sceGumLookAt` (0x08972014) on the struct's eye, target and up vector (+0x18), then the
      projection with `sceGumPerspective` (0x08971918). It runs the frame step 0x08804EF0
      itself, so each pass is one game frame.

35. **Subpixel positions** (2026-12-05). psprecomp's vertices now carry x and y in 12.4 fixed
    point, as the GE rasterizes them, with PPSSPP's software renderer as the reference
    (`external/psprecomp`, `src/render.c` and `src/hle/ge.c`).
    - Transformed vertices round as PPSSPP's ClipToScreen: x * 16 + 0.375 minus the 12.4
      offset, truncated. Through-mode positions keep a float's fraction.
    - Triangles are sampled 7/16 into each pixel. A sample exactly on an edge goes to the
      triangle for which that edge is not a right side or flat bottom.
    - A sprite draws the pixels whose centre lies within its corners, both included. Lines
      take max(|dx|, |dy|) / 16 steps; a line running left or up starts one subpixel back.
    - Test: `test_subpixel` in `tests/test_raster.c` (a half-pixel sprite, and two triangles
      with fractional corners that share an edge: no pixel drawn twice or missed).
    - Re-compared on the item 31 scenes against the same PPSSPP pictures: all 78 pairs went
      up, none down. Mean 0.9889 to 0.9966, minimum 0.9340 to 0.9415. SEBEC 1F's field went
      from 0.934 to 0.9995 and its elevator door from 0.953 to 0.9998.
36. **Fog, dithering, culling, drawing region and depth range** (2026-12-05). psprecomp's software
    renderer now handles five more parts of the GE state (`external/psprecomp`, `src/render.c` and
    `src/hle/ge.c`). Each pixel goes through them in the order of PPSSPP's software renderer: depth
    range, alpha test, fog, depth test, blend, dither.
    - Fog (FGE, FOG1, FOG2, FC): each transformed vertex gets a fog factor, (view z + FOG1) * FOG2,
      in the new `psp_vertex.fog` (1 while fog is off). The factor is interpolated, floored to
      1/256ths as in PPSSPP, and blends the colour toward FC. Not in through mode or clear mode.
    - Dithering (DTE, DITH0-3): the 4x4 matrix of signed values is added to red, green and blue
      after the blend, before clamping. Clear mode dithers too.
    - Back-face culling (BCE, CULL): CULL picks the winding that is kept; the odd triangles of a
      strip flip. Through mode is culled, clear mode never.
    - Drawing region: REGION2 bounds the scissor's far corner; drawing stops at the nearer of the
      two.
    - Depth range (MINZ, MAXZ): transformed fragments outside it are dropped, in clear mode too.
    - New `psp_draw_state` fields: `cull`, `cull_ccw`, `fog`, `fog_color`, `dither`,
      `dither_matrix[16]`, `minz`, `maxz`. Test: `test_ge_features` in `tests/test_raster.c`.
    - Left out because Persona never uses them (its library sends them once, at start-up):
      stencil, logic ops, colour test, bone matrices and block transfers.
    - `tools/scene_compare.py` now also reports `mad`, the mean absolute difference per channel
      (0-255), beside the score.
    - Re-compared on the item 31 scenes against the same PPSSPP pictures: every one of the 78
      pairs closer by `mad`. Mean `mad` 3.28 to 1.50, largest 8.44 to 8.10. Score mean 0.9966 to
      0.9968, minimum 0.9415 to 0.9412. The lowest pair, St. Hermelin Area after loading, differs
      only in its drifting cloud backdrop, likely the moment of capture. The game state was the
      same on both sides in every pair.
    - Morphing (MW0-7, the VTYPE morph count): the stride used to count one vertex set, so a
      morphed primitive read the wrong data. Each vertex now sums its sets, weighted, as
      PPSSPP's morph decoders do; in through mode only the colour is blended, and position
      and texture coordinates are the first set's. Persona does not morph: its 78 scene pictures came out
      byte-identical. The GE features added later are listed in psprecomp's
      `docs/RENDERER.md`, "Later GE features".

37. **An SDL3 window, optional** (2026-12-05). With `PERSONA_BAISER_DIR` pointing at a
    BaiserPortableRenderer checkout, window mode uses an SDL3 window, input and audio instead of
    the Win32 window, XInput and waveOut, which stay as the fallback and the default build.
    - The window runs on a host thread of its own (moved to the main thread in item 38), as the
      Win32 one did: the boot thread is a
      guest thread in psprecomp's cooperative scheduler, so waiting there for the display would
      stall the game. SDL's video is started on that window thread too, since SDL pumps events
      only on the thread that started it.
    - The picture goes through SDL's GPU API: the 480x272 display uploaded each refresh, scaled
      with the PSP's aspect, presented with vsync. F11 or Alt+Enter is borderless fullscreen,
      F2 switches sharp and smooth scaling.
    - Gamepads are mapped by position (the south button is Cross), with XInput's dead zone and
      trigger threshold, and read while the window is unfocused, as XInput was.
    - Play-tested on Windows: picture, keyboard, a gamepad, sound, fullscreen, scaling and a
      clean exit.
38. **The SDL3 window on the main thread, and a Linux build** (2026-12-05).
    - macOS lets only the process's main thread run a window, so BaiserPortableRenderer's window
      now lives there: `bpr_window_open` opens it, `bpr_window_run(quit)` runs its loop until it
      closes or `quit` returns nonzero, and `bpr_window_closed` may be asked from any thread.
      `bpr_window_start` is gone. The game cannot stay on the main thread beside it: psprecomp's
      boot thread is whichever thread initialises it, and that thread runs the guest. With
      `PERSONA_BAISER` in window mode, `main()` in `src/main.c` opens the window, then runs the
      whole game (setup, `module_start`, the yield loop) on a host thread with 16 MB of stack, as
      psprecomp gives guest threads, and runs the window on the main thread.
    - Presenting follows the game: a picture is drawn only when the vblank counter
      (`psp_display_vblanks`) has changed, with vsync, so a variable-refresh display runs at the
      game's rate. Window changes, and a game that stops presenting, still redraw every 100 ms.
    - Scaling has three filters, cycled with F2. Sharp bilinear is the default: a nearest copy at
      the largest whole multiple of 480x272 that fits, then a linear scale of that to the window,
      so pixels stay square and only their edges blend. Below twice the PSP's size it is plain
      linear. Nearest and linear are the others. F11 is borderless fullscreen; Alt+Enter is exclusive
      fullscreen at the desktop's display mode.
    - The host code no longer needs Windows. New `src/host_persona.h` has a lock, a detached
      thread and a sleep, on Win32 or POSIX; `src/audio_persona.c` (the WAV writer's thread and
      the ring's lock) and the stall watch in `src/main.c` use it, so the stall report (item 27)
      now works off Windows too. waveOut stays Windows-only. Also: `fseeko`/`ftello` for 64-bit
      ISO offsets (`src/io_persona.c`), `gmtime_r`/`localtime_r` (`src/hle_persona.c`), a
      wall-clock timer for the headless `seconds` (`clock()` counts CPU time on Linux) and
      `_Exit`.
    - Linux: built and run in WSL with Ubuntu 24.04, gcc 13 and Ninja, configured with
      `-DPERSONA_BAISER_DIR`, without FFmpeg (Ubuntu's `libavcodec-dev` and `libavutil-dev`
      exist, but were not used). SDL3's X11, Wayland and audio backends need the dev packages
      listed in building.md. Headless pictures at 10, 20 and 30 s of game time were byte-identical
      to the Windows build's. Not yet tested on Linux: the window, and sound through speakers.
      Without `PERSONA_BAISER` a window still needs Windows (psprecomp's Win32 window).
    - macOS: at this point only BaiserPortableRenderer had been built there, once, on a CI runner
      (commit a4bb364). Since item 52 the port is built and tested on macOS in CI and ships as a
      macOS app; it has not been played there.
39. **A GPU renderer, optional** (2026-12-05). The SDL3 build (`PERSONA_BAISER_DIR`) now links
    BaiserPortableRenderer's `baiser` library (before: `baiser_platform`), a backend for
    psprecomp's GE interpreter (`psprecomp/render.h`). `PERSONA_RENDERER=baiser` turns it on in
    `run()` in `src/main.c`: it draws through SDL's GPU API (Direct3D 12 or Vulkan) at the PSP's
    480x272. Without the variable the software rasterizer draws, as before. When no GPU takes DXIL
    or SPIR-V, the port logs `persona: no GPU backend, drawing in software` and does the same.
    - Every primitive is drawn twice: by the GPU into a render target per VRAM framebuffer, and by
      psprecomp's software rasterizer into VRAM. VRAM stays exact for anything the game's CPU
      reads, and the two pictures can be compared. The SDL3 window shows the GPU's picture when
      the GPU drew the displayed framebuffer.
    - Host code that writes VRAM has to say so: `hle_AvcCsc` in `src/mpeg_persona.c` now calls
      `psp_render_vram_access` for the movie frame it copies in, so the GPU re-reads VRAM before
      drawing over it.
    - `BPR_CHECK=1` reads the GPU's picture back every frame and compares it with VRAM: the mean
      absolute difference per channel (0-255, as `mad` in item 36) and the share of pixels off by
      more than 8 in any channel. A `bpr check:` line is logged every 120 frames and for any frame
      above 4, with the running mean and the worst frame. `BPR_CHECK_DIR=<folder>` saves the first
      20 frames above `BPR_CHECK_MIN` (default 1), from frame `BPR_CHECK_FROM` on, as
      `fNNNNNN_gpu.ppm` and `fNNNNNN_sw.ppm` pairs.
    - The headless report ends with a `bpr:` line: render targets, pipelines, textures not drawn,
      primitives drawn in software (the few cases listed in item 50; Persona's scenes send none),
      runs that read their
      target, pictures and depth buffers copied back to VRAM (with the pixels unlike the
      software's under `BPR_CHECK`) and texture-pack images let go for the budget. (A primitive too long for one batch, over 10,920 vertices, was
      once skipped and counted there; since 2026-12-06 it is split into pieces.)
    - Rules the GPU path had to follow to match the software rasterizer:
      - The GE samples a pixel 7/16 into it (item 35), so triangles are shifted by 1/16 pixel.
      - Sprites cover the pixel centres within their corners, the far edge included.
      - Flat shading uses the last vertex's colour.
      - The texture cache key includes the CLUT's contents. Without it the dungeon showed wrong
        textures.
      - Dither is added after the blend (item 36). When a dithered source term goes below 0, a
        UNORM target clamps the shader's output at 0, so those draws take a second GPU pass.
        Without it, dark HUD overlays came out up to 9 levels too bright.
      - Lines and points are drawn as one-pixel quads, on exactly the pixels the software's line
        stepping lands on.
      - On 1:1 sprites, interpolated texture coordinates land a hair either side of a 1/16-texel
        step. They are snapped to the step when within 1/1024. Without it a whole textbox border
        row was 11 levels off.
    - Results on Direct3D 12, compared every frame: four 3D scenes from `tools/scene_compare.py`
      (school infirmary, shrine map, hospital 2F, wall hole) have a mean absolute difference of
      about 0.01, a worst frame of 0.081, and under 0.05% of pixels off by more than 8. Before the
      rules above, the means were 0.5 to 0.9 and the worst frame 4.6. The title screen on Vulkan
      (the Linux build, in WSL): 0.001.
    - Drawing above 480x272 came in item 40. Performance was not measured here, and the GPU path
      had been run headless only; item 43 runs it in the window.
40. **The GPU renderer beyond the PSP's picture** (2026-12-05). With `PERSONA_RENDERER=baiser`,
    `run()` in `src/main.c` reads three variables and passes them to BaiserPortableRenderer's
    `bpr_backend_options(scale, msaa, full_colour)` before `bpr_backend.init`. Without the GPU
    renderer they do nothing.
    - `PERSONA_SCALE`: the GPU draws at 1 to 8 times 480x272 (default 1). `0` picks the smallest
      whole multiple that covers the primary display's height: 8x on a 2160-pixel-high display.
    - `PERSONA_MSAA`: 2, 4 or 8 samples of multisample anti-aliasing, reduced to what the GPU
      supports for both the colour and the depth format. Default off.
    - `PERSONA_FULL_COLOUR=1`: dithering is left out, and so is the rounding to 16-bit
      framebuffers (Persona's framebuffers are 8888, so it does not need it), so gradients are
      smooth.
    - The startup log says what was chosen: `bpr: GPU backend on <driver>, <N>x, MSAA <N>x`, with
      `, full colour` when set.
    - The software rasterizer still draws into VRAM at 1x, for the game's own reads (opt-in since
      item 44). VRAM the CPU
      wrote (the dialog overlay) is drawn into the scaled picture nearest-neighbour,
      so it keeps the PSP's detail. Lines (the minimap) are one PSP pixel thick at every scale, and
      the dither matrix steps by PSP pixels. Textures are the PSP's own (replacement came in
      item 41); bilinear-filtered textures look smoother when scaled, as in an emulator.
    - `BPR_CHECK` still works when scaled: each scale x scale block's mean is compared with the
      software's pixel, so scaled runs differ on edges. Hospital 2F: a mean absolute difference of
      about 0.7 at 2x and at 4x, 0.77 at 4x with 4x MSAA, against 0.010 at 1x (unchanged by this
      item). With `BPR_CHECK_DIR` a scaled run also saves the full-size GPU picture as
      `fNNNNNN_gpu_Nx.ppm`, beside the 480x272 pair.
    - The SDL3 window presents the scaled picture; its sharp-bilinear filter (item 38) now takes
      the whole multiple from the scaled picture.
    - Checked headless only: Direct3D 12 at 2x, 4x, 4x with 4x MSAA, 8x (through scale 0), and
      full colour at 2x; Vulkan (the Linux build, in WSL) at 3x with 4x MSAA. In the window
      (item 43), 8x with 4x MSAA on Direct3D 12 keeps the game's 59.94 frames a second through the
      intro and title.

41. **Texture packs in PPSSPP's format** (2026-12-05). With `PERSONA_RENDERER=baiser`, the GPU
    renderer loads texture replacement packs as PPSSPP does, so a pack made for PPSSPP for this
    game works unchanged. `run()` in `src/main.c` passes the pack folder and a dump folder to
    BaiserPortableRenderer's `bpr_backend_textures(pack, dump)` before `bpr_backend.init`. The
    software renderer ignores packs.
    - `PERSONA_TEXTURES=<folder>`: the pack. Default `<root>/ms/PSP/TEXTURES/ULUS10432`, `<root>`
      being the command line's root folder (default `extracted`; `PERSONA_SAVE_ROOT` does not move
      it), the same place PPSSPP keeps it under its memory stick. A pack is a folder with
      `textures.ini` and/or images named by hash: 24 hex digits, optionally `_N` for a mip level.
    - `PERSONA_TEXTURE_DUMP=<folder>`: each decoded texture is saved as a PNG under the name a pack
      uses, for making packs. Dumps are full size, as PPSSPP's, cropped only by a pack's
      `[hashranges]`.
    - Read from `textures.ini`: `[options]` `hash` = `quick`, `xxh32` or `xxh64` (required),
      `ignoreAddress` and `reduceHash` (both forced off with `quick`, as in PPSSPP); `[hashes]`,
      including wildcard keys and empty values (leave that texture alone); `[hashranges]`;
      `[filtering]` (nearest, linear, auto); `[reducehashranges]`.
    - The key's palette part needs to know how much of the CLUT the game loaded. psprecomp's
      `psp_draw_state` (`include/psprecomp/render.h` in the fork) gained `clut_cmode` (CMODE's
      24 bits as written), `clut_load_bytes` (the bytes the last CLOAD with a nonzero size copied)
      and `clut_max_bytes` (the most any CLOAD has copied), set in `src/hle/ge.c`. Its CLUT cache
      grew from 1 KB to 2 KB, since a CLOAD can copy up to 2016 bytes; textures still read the
      first 1 KB.
    - The hashing and lookup rules were learned by reading PPSSPP's texture replacer source; the
      code is written fresh, nothing copied. xxHash is implemented from its published
      specification.
    - Added 2026-12-06: `textures.zip` (it wins over the folder), the `[games]` entry for
      ULUS10432 (`bpr_backend_game`, called from `run()`), DDS (BC1, BC2, BC3, BC7), KTX2 (Basis
      ETC1S or UASTC) and ZIM images, mip levels (`_N` files or the levels inside a DDS or KTX2,
      drawn trilinear on the GPU whatever levels the game set), `video` and
      `skipLastDXT1Blocks128x64`/`128x128`, padding of an image hashed over a `[hashranges]` part,
      and PPSSPP's `maxSeenV` (a 512-tall texture's hashed height grows per cache entry).
    - Movies: `hle_AvcCsc` (`src/mpeg_persona.c`) reports each decoded frame (0x08D19010 and
      0x08DA1010, 480x272 at stride 512) with psprecomp's `psp_render_video`. Textures there are
      a video's for 4 frames: a pack leaves them alone unless it sets `video`, and above 1x they
      are drawn with Catmull-Rom bicubic filtering.
    - Checked: the hashes match PPSSPP's quick hash and xxHash's reference on 95 test inputs;
      BaiserPortableRenderer's unit tests cover keys, wildcards, ignore markers, `[hashranges]`,
      filtering, zip packs, `[games]`, levels, DDS and ZIM; a zipped BC1 DDS with a full mip chain
      replaced the title's background; an HD UI pack of 693 PNGs (xxh64, `reduceHash`) draws the
      field menu correctly at 2x, from the folder and as `textures.zip` alike; with no pack the
      title, hospital and dungeon scenes stay byte-identical.
    - Against PPSSPP's own dump (2026-12-06; PPSSPP with `SaveNewTextures`, quick hash, the
      title scene): all 25 textures PPSSPP saved have the same names in the port's dump, and one
      of them, recoloured under PPSSPP's file name, replaced the title's background. The port
      dumps 4 more, 512x512 at 0x0910xxxx: an image file still being read in by 0x08964600, saved
      half-loaded. PPSSPP re-hashes a texture that keeps changing less often, so it never saves
      those in-between states. They are harmless for a pack.

42. **Frames in between for the GPU renderer** (2026-12-05). With `PERSONA_RENDERER=baiser`,
    `PERSONA_SMOOTH=1` draws frames between the game's, so a display faster than the game's frame
    rate gets a new picture at every refresh. `run()` in `src/main.c` passes it to
    BaiserPortableRenderer's `bpr_backend_smooth` and installs the dungeon camera hook from
    `src/camera_persona.c` with `bpr_backend_camera(persona_camera_capture, persona_camera_move)`,
    both before `bpr_backend.init`. Without the GPU renderer nothing changes.
    - BaiserPortableRenderer records each frame the game shows (every primitive's draw state,
      input vertices and matrices); the window thread draws the newest one again at every
      refresh. While the host's camera hook reports a known move, 3D primitives drawn with the
      captured view are drawn through the camera predicted for that moment, with no delay; 2D
      stays as drawn, and a move that just ended holds the last frame. Otherwise primitives are
      blended between the last two frames (one frame of delay): paired by vertex address, type and
      vertex count, then order; matrices blend (rotation by quaternion slerp, scale and translation
      linearly); 2D vertices move linearly unless one jumps more than 64 pixels; a move over 2000
      units or a turn over 0.75 counts as a cut.
    - psprecomp (`external/psprecomp`, `include/psprecomp/render.h` and `src/hle/ge.c`):
      `psp_xform` now carries the fog terms (`fog_end`, `fog_slope`: FOG1, FOG2), so a primitive
      drawn through other matrices gets its fog again. `psp_draw_state` gained `vaddr`, the
      primitive's first vertex address (the index list's when indexed), for pairing primitives
      across frames; it is not part of the state id.
    - Persona presents twice per game frame. A present keeps a frame only when new primitives
      were drawn into the target it shows, so the second present changes nothing.
    - The dungeon camera: the dungeon draw (0x08854448, item 34) sets VIEW = RotZ(roll) ·
      LookAt(eye, target, up), roll being the float at 0x08A5DD0C. The dungeon struct (its
      address at 0x08CCBD5C): eye at +0x00, target at +0x0C, up at +0x18 (floats with whole
      values); the cell's x byte at +0x2A and y byte at +0x2C (the cell's centre at (300x,
      -300y) in x and z); +0x30 the facing; +0x31 the facing a turn goes to, (+0x30 - way) & 3;
      +0x32 the last step's kind (1 a walk forward or a step right, 3 a step left, 2 a step or
      bump back; it stays set after the step, and a bump forward leaves it as it was); +0x33 = 1 while turning; +0x34 the angle (s32, 1024 a right
      angle, a multiple of 1024 at rest).
    - The turn (0x0885548C) adds 126 · way to the angle for 7 frames, then a last frame sets it
      to the start ± 1024 (a step of 142), drawing each frame. It computes θ = angle · k0 · 2 · k1
      (k0, k1 the floats at 0x08A5DD40 and 0x08A5DD44), A = (int)(sin θ · s) and B = (int)(cos θ
      · s) (s the double at 0x08A66358), then eye = (300x - (150B >> 12), -300y - (150A >> 12))
      and target = eye + (5000B >> 12, 5000A >> 12) in x and z: the eye 3 behind the centre, the
      target about 120 ahead.
    - A walk or a side step moves the eye 30 units a frame along x or z, 10 frames a cell, and
      sets the new cell (+0x2A, +0x2C) on its first frame. The eye rests 3 or 4 units behind the
      cell's centre, depending on the facing (the turn's integer cut of sin and cos). A bump into
      a wall, forward or back, keeps the cell and moves the eye 18 units a frame for 3 frames,
      then back the same way (measured from the struct at each flip, 2026-12-06).
    - A door in the dungeon's wall (Underground Passage B1F, (7,19) going south) cuts straight
      to the room's isometric view: the camera does not move first. Inside, the dungeon struct
      holds other data (non-finite floats), which the hook reads as no known move.
    - Stairs (Underground Passage B1F, 2026-12-06): on the ramp at (14,2) the eye's height
      follows the floor's steps, 25, 5, 25, 5, 15... units a frame, with no rule to carry on;
      predicted as a plain walk, those frames were off by a mean of 4 to 18. The hook now follows
      the stair walk's measured path (item 49). Going up to 1F, the first frame moves the eye from
      height -300 to 0 and changes the floor byte at +0x26; the rest is a plain walk. That first
      frame is not predicted (blended).
    - The hook (`src/camera_persona.c`): `persona_camera_capture` reads the struct as each frame
      is shown. While turning it saves the cell, angle, way and the game's constants; between
      whole frames it uses unrounded sin and cos, plus the game's rounding blended across the
      frame, so whole frames match the game. For a walk or side step (the eye moved along one
      axis since the last frame, 30 units) it saves where the eye stops: the new cell's centre
      plus the offset the eye had at its last rest. A bump (18 units a frame) is predicted out
      and back from its phase, and stairs along their measured path (item 49).
      `persona_camera_move` builds the VIEW the game drew with and the one t game frames later.
      `PERSONA_CAMERA_LOG=1` logs the camera and the struct's bytes +0x24 to +0x37 at each
      capture, and how far the last prediction was off (item 49).
    - The city map outside the dungeons is all 2D, with no camera to predict (item 49).
    - BaiserPortableRenderer's checks: `BPR_REDRAW_CHECK=1` (headless) draws each shown frame
      again and compares it with the game's picture, and compares a frame the camera hook moved
      on by one game frame with the game's next. `BPR_REDRAW_DIR=<existing folder>` with
      `BPR_CHECK_FROM=<frame>` saves 40 frames as PPM: `fNNNNNN_game`, `_half` (half a frame
      later) and `_half_cam` (half a frame later, moved by the hook).
    - Results (headless): frames drawn again were bit-identical to the game's
      (mean absolute difference 0.0000) over about 2,400 frames. Frames moved on by the hook
      against the game's next frame: a mean of 0.1 to 0.8 for right and left turns, walks and
      both side steps; what is left is the HUD and minimap, which are not moved. Bumps forward
      and back: 0.38 to 0.53 (2026-12-06). In the window on a 144 Hz display (item 43), a
      picture went out at every refresh: 6,166 of 6,364 presents 7 ms apart.
    - Later fixes (2026-12-06, BaiserPortableRenderer): a frame is drawn again only when it
      starts by covering the 480 shown columns (every Persona frame does: a clear sprite), and
      texels or VRAM snapshots that change while smoothing go into a new GPU buffer, so a kept
      frame keeps the texels it was drawn with (77 to 238 buffers a scene). The title, the
      hospital, two more saved scenes and the dungeon all redraw bit-identically. psprecomp's software
      backend now drops a sprite with a corner behind the eye, as PPSSPP does, and clips a
      sprite's loops to the scissor.

43. **The window's frame rate, and the software rasterizer's cost** (2026-12-06).
    - BaiserPortableRenderer's `BPR_PACING=1` prints, when the window closes, the time between
      presents (a count for each whole millisecond) and the vblanks that passed with no picture
      of their own. The window is closed with a close message, so no input is needed.
    - The first window run (GPU renderer, 1x, 144 Hz display, intro and title, 45 s) presented
      every 12 to 14 ms: the game ran at 73 to 77 frames a second. Headless, a game frame is one
      vblank wait (`sceDisplayWaitVblankCB` in the end-frame routine, item 33), and without the
      fixed clock psprecomp's vblank wait advanced virtual time by a frame but spent at most
      about 1 ms of real time, so nothing held the game to the display's rate.
    - psprecomp's `psp_threadman_frame_wait` (the fork) now, without the fixed clock, parks a
      tick at a time until the next vblank of a 59.94 Hz grid on the host clock, as the PSP's
      display does. A frame that takes longer than a vblank waits for the next one, as on
      hardware. The wait still counts as one frame of virtual time, so the game's system time
      keeps step with real time. With the fixed clock (headless) nothing changes: the 16 reference screenshots
      are the same. After the fix the presents sit at 16 to 17 ms; at 8x with 4x MSAA too; with
      `PERSONA_SMOOTH=1` a picture goes out at every refresh (7 ms).
    - The software rasterizer still draws every frame into VRAM beside the GPU renderer. Timed
      around its draw entry, it took about 37 of 40 s of a headless hospital run (about 16 ms a
      game frame), with or without the GPU renderer; with texturing stubbed out the run took
      about half as long. psprecomp's `src/render.c` now takes the framebuffer and depth buffer
      as host pointers once per draw rather than through the checked accessors per pixel,
      clamps a triangle's box to the scissor and steps its edge functions a pixel at a time.
      The hospital run went from 44 to 46 s to 35 s of wall time, with byte-identical
      screenshots. A per-thread pointer cache for texel reads made it slower (45 s) and was
      dropped.

44. **Software drawing opt-in for the GPU renderer** (2026-12-06). Item 43 found the software
    rasterizer, which drew every primitive into VRAM beside the GPU, costing most of a frame. The
    game's CPU reads a framebuffer in one place (the battle start's copy, item 33), so
    BaiserPortableRenderer now draws with the GPU alone unless `BPR_SOFTWARE=1` or `BPR_CHECK` is
    set.
    - When something reads a framebuffer the GPU drew since (`vram_access` with write 0: the CPU
      through `psp_read`, a GE block transfer, a texture read from it, a host screenshot), the
      GPU's picture is downloaded into VRAM, reduced to 1x by each block's mean, once until the GPU
      draws there again. Depth stays as VRAM has it.
    - CPU writes keep going back to the GPU, but only the rectangle written, since the rest of VRAM
      may be stale. The save/load panel (`src/overlay_persona.c`) now reports its write a row at a
      time, so its rectangle is the panel's.
    - `src/main.c` reports a read of the shown framebuffer before every screenshot and every
      scripted wait on the picture (`screen_sync`), so headless runs see the GPU's picture.
    - A primitive the GPU path leaves to the software (stencil, logic op, colour test, a partial
      write mask, game mip levels, texture projection) turns software drawing on for the rest of
      the run, after every target's picture is copied to VRAM, and says so once. Depth in VRAM is
      then as it was, so until the game next clears it, depth-tested primitives there may be off.
      None of the scenes below has one. Item 50 replaces this with software drawing one
      primitive at a time.
    - Headless (fixed clock), the same scripts with software drawing on and off: title 17 s to 2 s,
      hospital 44 s to 7 s, dungeon 46 s to 8 s, a battle 84 s to 13 s, the load panel 89 s to 16 s,
      with the same frame counts. The screenshots differ by a mean of 0.000 to 0.080 (the GPU's
      picture against the software's, as `BPR_CHECK` measures); the load panel's is identical. The
      battle start's copy is one download, at frame 4654 of that script; its shattering-tiles
      frames match (71 frames, mean 0.013). At 2x the run went two frames later: the scripts'
      `settle` waits watch the picture, here the GPU's reduced to 1x, and one ended later. Allowing
      for that, the battle frames differ by a mean of 1.4, as a still frame does at 2x.
    - In the window: 1x presents at 16 to 17 ms; 8x with 4x MSAA and frames in between at every
      refresh of a 144 Hz display (6,144 of 6,360 presents at 7 ms, none above 16 ms).
    - Limits, none reached by Persona (counted in the five scenes): separate CPU writes to one
      target merge into one rectangle, so VRAM between them goes back too; depth is never copied
      back; a copy-back writes the target's whole 272 rows; VRAM written without a report (a
      disc read into VRAM) would be replaced by the GPU's picture at the next copy-back. Item 45
      removes all but depth.
    - BPR_PACING's report is now printed when the close is asked for, before the game's thread can
      end the process; it was sometimes lost.

45. **The copy-back's limits, and the window's idle core** (2026-12-06).
    - A copy-back writes only the box the GPU drew into since the last one (the scissor-clipped
      bounds of its primitives), so VRAM elsewhere keeps what the CPU put there.
    - Reports of CPU writes now come before the write (render.h's contract): GE block transfers,
      `psp_mem_write_block`, the host's disc reads (`src/io_persona.c`, newly reported), movie
      frames (a row at a time, `src/mpeg_persona.c`) and the save/load panel. Guest stores were
      already reported first.
    - Two CPU writes are kept as one box only when together they are one; otherwise the first
      goes back to the GPU before the second is noted. A write whose box would be larger than it
      (part of a pixel, or several rows begun or ended part way, which widen to whole rows) first
      gets the GPU's picture into VRAM, and so does a change of a framebuffer's stride or format.
      A snapshot so never takes pixels VRAM has stale.
    - Depth is still not copied back. The game's CPU reads depth only in the battle start's copy
      (item 33): from the second buffer, 0x04088000, its last 0x37400 bytes are the depth
      buffer's at 0x04110000. The battle's frames match without it. SDL's GPU API can neither
      download nor sample a multisampled depth buffer, so it would take a resolve pass of its own.
      Item 50 copies depth back when it is read, with MSAA from a colour target every pass
      writes beside the picture.
    - In the window, the SDL loop waited for events with `SDL_WaitEventTimeout(1)`, which came back
      at once on Windows: about 300,000 passes a second, one core busy. It now polls and sleeps a
      millisecond when there is nothing new to show. Over 45 s at 1x the process used 46.4 s of
      CPU before and 5.6 s after; presents still land at 16 to 17 ms.
    - Checked as in item 44: the five scenes' shots against software drawing differ by the same
      0.000 to 0.080, the load panel by 0.000; the battle start's 71 frames by a mean of 0.013.
      The scripts' `settle` waits read the screen every frame, so a scene run copies back
      900 to 2,200 times; play without them copies back at a battle start and for screenshots.

46. **The field's frame rate, and PSP speed** (2026-12-06).
    - Measured in the Mikage Hospital field, the port already runs at the PSP's 40 frames a
      second (39 to 40 measured), headless and in the window. PPSSPP shows 40.0 there:
      its frames alternate 1 and 2 vblanks, because Persona adds a vblank wait to a frame whose
      measured load (item 33) is under 100%. So item 33's note that the field plays up to 1.5
      times as fast as in PPSSPP no longer holds there.
    - psprecomp (the fork) can now make a frame take as long as its work would on a PSP, opt-in
      with `PERSONA_PSP_SPEED=1` (`src/main.c` calls `psp_clock_set_psp_speed`). The CPU's work is
      counted in cycles (`psp_cycles`): the generated code adds each stretch's cost as it enters
      it, 1 per instruction and 29 for `div.s` and `sqrt.s` (VFPU instructions count 1 for now;
      a branch taken part way still counts the whole stretch). The count needs the code emitted
      again with the fork's `allegrexrecomp` (`PSP_CYCLES` at each label); without it only the
      GE's work is counted.
      The GE's (`psp_ge_cycles`) follows PPSSPP's estimate: 2 per command; per vertex 20, plus 10
      with lighting on, 7 per light on, 20 for generated texture coordinates and 5 per morph
      weight when there is more than one; a block transfer w × h × bytes per pixel × 1.6. Both
      run at 222 MHz.
    - Fixed clock (headless): the work moves the virtual clock, so the game's own clocks see it,
      and a vblank wait ends at the first vblank after the work since the last one.
      `sceDisplayWaitVblank` counts every vblank a wait spans.
    - Real time (the window): the virtual clock there also adds up every thread's sleep
      timeouts, so it can't time a frame's work. The wait takes the work from the cycles run
      since the last vblank instead, and ends at the first vblank of the 59.94 Hz grid (item 43)
      after it.
    - In both, more than 8 frames of work at once (a load) is not caught up afterwards.
      `PSPRECOMP_SPEED_LOG=1` logs each frame's work.
    - With it on, the hospital field runs at 40 frames a second headless and about 37 in the
      window, where host noise adds to the measured work. Off (the default), frames keep a
      steady pace.
    - `PERSONA_LIVE` (running.md: Scripted runs) now also works in window mode, its presses replacing the
      keyboard's, so a script can be timed at real speed.

47. **The last frames of a movie** (2026-12-06). At the end of a movie's stream,
    `src/mpeg_persona.c` now drains FFmpeg's H.264 decoder with empty packets, so frames it held
    back for reordering are still shown, each as one more access unit (an open issue until now).
    Persona's movies have no B-frames, so nothing was held back there: MV1C shows all 3,736
    of its frames. `PERSONA_TRACE_MPEG=1` logs each decode and the drain.

48. **Importing PPSSPP's saves** (2026-12-06). `PERSONA_IMPORT_PPSSPP=<folder>` (PPSSPP's memory
    stick, or its `PSP/SAVEDATA` folder) imports PPSSPP's saves on the game's first
    `sceUtilitySavedataInitStart` (`src/savedata_persona.c`, `src/ppsspp_save.c`).
    - Persona uses secure savedata, so PPSSPP keeps each data file encrypted as the PSP's
      firmware does (sceChnnlsv over the KIRK engine): a 16-byte header, then the data XORed
      with a keystream, so each file is 16 bytes longer than the game's buffer (540 vs 524 for
      `SYSI`, 19,352 vs 19,336 for a slot). PARAM.SFO's
      `SAVEDATA_PARAMS` names the mode in its first byte; PPSSPP's saves use 0x41 (mode 5), the
      only one handled. The seed is the header XORed with the game's 16-byte key and a mask,
      decrypted with KIRK key 0x12 (AES-128), then XORed with a second mask. The keystream's
      blocks are AES-128 decryptions with KIRK key 0x64 of counter blocks (12 bytes of the seed,
      then a 32-bit counter from 1), each XORed with the counter block before it.
    - The game's key is read at run time from `SceUtilitySavedataParam` + 0x5DC. The KIRK keys
      and masks are public PSP constants, kept in `src/ppsspp_save.c`; AES comes from psprecomp's
      `allegrexrecomp` (linked as `allegrex_core`).
    - Every `<gameName>*` folder is imported: the data file decrypted (a save that isn't
      encrypted is copied), and `PARAM.BIN` written from PARAM.SFO's title, save title, detail
      and parental level, as the port writes it. A save the port already has is never
      overwritten.
    - Result: an imported slot shows in the load list and loads to the place it was saved.

49. **Stairs and the city map in the frames in between** (2026-12-06). Item 42 found the eye's
    height on the ramp at (14,2) of Underground Passage B1F changing by 25, 5, 25, 5, 15 units a
    frame, and left it unpredicted. Addresses are absolute guest addresses with Persona's module at
    0x08804000.
    - The stair walk is the function 0x08857F78, called with +1 (down) or -1 (up) after the move
      check sets the word at 0x08B93E44 to 1 (down) or 2 (up); the walk clears it near its end.
      The walk covers two cells. Halfway it tests flag 0x2000 on the tile walked into
      (0x088582B4), which only toggles a bit at 0x08CCBD90 and calls 0x0884C300 (apparently a
      sound); the height changes either way.
    - Each frame it moves the eye 30 units along the facing. On the slope it changes the height by
      15 ∓ 10 units a frame (alternately 25 and 5), and between two drawn frames it snaps the
      position to the cell's centre and the height to the half-way level, so one drawn frame moves
      90 along and 40 in height. Height levels are 150 apart (the eye's height is -150 on B1F's
      upper level, -300 below).
    - Drawn frames (along, height): 30,0 four times; 30,25; 30,5; 30,25; 30,5; 90,40; 30,5; 30,25;
      30,5; 30,15; 30,0 three times; 60,0. That is 17 frames, 600 along and 150 in height. Measured
      from the dungeon struct at each flip, (14,1) to (14,3) and back; the same both ways.
    - The walk's x and z, and the point looked at, are written every frame by code at
      0x08857904-0x08857938 (in the walk, 0x08857758) from integers (the eye's x from
      0x08CCBD48); the height is written elsewhere, and only when it changes.
    - The hook (`src/camera_persona.c`, `stair_frame`) finds the frame of the walk: from the
      height step and the height above the last level while the height changes; from the flag at
      0x08B93E44 and the distance to the new cell's rest for the first four flat frames; from
      where the walk ends for the last flat frames. It then predicts up to six frames ahead along
      that path.
    - `PERSONA_CAMERA_LOG=1` also logs, each frame, how far the previous frame's prediction one
      game frame on is from the camera the game drew ("a frame ahead, off by X"), and "stairs,
      frame k of 17". Result: off by 0 on all 46 stair frames (down and up) and on 25 walk and
      turn frames.
    - A pixel check with `BPR_REDRAW_CHECK` was not possible: the test put the party next to the
      stairs by writing its position, and the 3D view stays black after that (the floor's geometry
      around the party is not loaded), so the check compared black frames. Not yet tested on
      pictures.
    - A floor change (the first frame going up to 1F, item 42) is still not predicted.
    - The city map has no camera to predict (3rd Ward map, a GE trace with
      `PERSONA_TRACE_FRAMES` while walking, and screenshots). Every primitive is 2D (through
      mode). The map is one full-screen sprite of an 8-bit CLUT image in RAM at 0x0906C6A0
      (512x512, buffer width 480) that the CPU draws; while the party walked about 20 pixels down
      the screen, the image did not scroll and the labels stayed put. Only the party marker (a
      64x64 sprite) moves, about 1 pixel a frame, and smoothing blends it like any 2D sprite. The
      global LookAt camera (eye at 0x08982314, target at 0x08982308, up at 0x089822FC, set by
      0x08805680) stays at eye (0,0,0) looking down +z there.

50. **More of the GE on the GPU** (2026-12-06, BaiserPortableRenderer).
    - Drawn on the GPU now: the colour test; the game's mip levels when each is half the size
      of the one before and they share one palette (the level, and the 1/16 step toward the next,
      chosen per triangle as the software chooses it); texture projection, u and v divided by
      q at each vertex.
    - Left to the software: stencil, logic ops other than copy, write masks that keep part of a
      channel, slope-mode levels, levels the GPU path doesn't draw and projected vertices with
      q <= 0. These are now drawn one primitive at a time: the target's picture goes to VRAM,
      the software draws the primitive there, and the box it can cover goes back to the GPU
      before the next GPU draw. Item 44's switch to software drawing for the rest of the run is
      gone. A frame with such a primitive isn't drawn again by smoothing. Later in this item
      the GPU took over all of these but three: a projected vertex with q <= 0, a mip level past
      1024 texels and a primitive past its target's stride. Since BaiserPortableRenderer 0.2.0 it
      draws the first and the last too. Left are mip levels past 1024 texels and, past the stride, a
      primitive as wide as the stride, one with a vertex behind the eye, or one using depth of
      another stride.
    - Smoothing (item 42) now draws a frame that repaints only part of its buffer again, from a
      copy of the buffer taken before its first primitive (not with MSAA).
    - With MSAA the samples are resolved into the picture once, when something reads it.
    - `BPR_PACK_MB` (default 512, 0 for no limit) caps the GPU memory texture-pack images take:
      the images drawn longest ago are let go and loaded again when next drawn. A pack image
      padded for a `[hashranges]` part keeps its mip levels. The texture cache, half full, now
      lets go the textures not drawn in the last 60 frames rather than all of them.
    - One transfer buffer is kept from flush to flush, and a draw sets only the state that
      differs from the draw before: a GPU-only headless dungeon walk ran about 12% faster.
    - `BPR_REDRAW_CHECK` draws into a picture of its own, so the window no longer shows its
      redraws.
    - `test_bpr_features` (with `PERSONA_BAISER_DIR`, skipped without a GPU) draws one frame of
      each of these features on the GPU and in software and compares them, and checks that a
      partial frame is drawn again from the picture before. A frame fails on any pixel that
      differs (the renderer takes the software's barycentrics at the PSP's size, see below); the
      run fails on a texture not drawn or a primitive left to the software (before
      BaiserPortableRenderer 0.2.0, frames 23 and 25's were). Later frames: the doubled-alpha blend
      factors, strict depth tests between near-equal depths, and what Persona never draws (every
      texture format, 16-bit framebuffers, every blend op, the texture functions, lines and
      points, partial clears, transformed primitives, a target drawn as a texture, a 512 x 512
      target past the 480 x 272 a screen shows, the stencil from triangles that overlap each
      other, depth the GPU wrote read as a texture through VRAM's mirror at 0x04600000: the
      renderer builds the texture on the GPU where it can, and under `BPR_CHECK` also copies its depth
      back, and the run fails unless that matches the software's;
      a palette the GPU drew, loaded as the GE's CLOAD now reports it, through a T8 texture; mip
      levels of their own sizes with a CLUT4 palette per level, and slope mode, whose level the
      shader now takes per pixel from w; a projected texture with a corner at q <= 0, between
      GPU draws with depth (before renderer 0.2.0 the software drew it, and its picture and depth had
      to come back to the GPU); a 256 x 1024 target drawn down in steps, its textures and
      depth growing from 272 rows to 512 and 1024 while keeping what VRAM had; a 256-wide target
      drawn past its stride, which goes on into the next rows, as on the PSP). Under
      `BPR_CHECK` every copy-back is compared with the software's VRAM instead of written, and the
      run fails on one unlike it; a second run (`bpr_features_written`) draws with the GPU alone,
      its copy-backs written, and the VRAM the test reads back after nine frames (a 16-bit
      target, a target drawn as a texture, the 512 x 512 and 256 x 1024 targets, depth three
      times, the palette twice, the screen) must hash the same as the software's in the first. Since the renderer reads its target in the shader for what the GPU's blending
      can't do, blends on 16-bit framebuffers, the absolute-difference op, the stencil, logic
      ops and partial write masks match the software; Persona's own scenes draw none of these.
      Two more runs draw the same frames twice as large (`bpr_features_2x`) and with 4x MSAA
      (`bpr_features_msaa`), where the GPU samples elsewhere in each PSP pixel: a frame fails
      past a mean of 8 (the worst, filtered noise textures, is 7.3; frame 7, whose depths are
      set for the PSP's sample points, is left out), and the pictures copied back past 100,000
      pixels unlike the software's (24,420 at 2x, 52,229 with MSAA); VRAM read back isn't hashed
      there. With MSAA what reads the target reads the resolved samples, so there too no
      primitive goes to the software, and depth is read back from a colour target every pass writes
      beside the picture. In both runs depth is only counted: at 2x it is read a quarter pixel from
      the software's sample point, and with MSAA the GPU (since renderer 0.1.1) draws triangles where
      the GE puts them, without the software's 1/16 pixel nudge, so a steep slope's whole buffer is
      off either way. With MSAA no picture before is kept, so
      the redraw of the partial frame is not checked there.
    - On a second vendor's GPU (an AMD integrated Radeon, through `BPR_LOW_POWER=1`) every
      textured frame read one texel: SDL's Direct3D 12 backend views a storage buffer as raw,
      and the shader had declared it a `StructuredBuffer`, which NVIDIA's driver let pass; it is
      a `ByteAddressBuffer` now. Frames 6, 12 and 13 were then a step off on a few pixels on both
      APIs: AMD's blend unit rounds the product of a factor (1 - As) unlike `mul8`. The renderer
      now draws two such blends at init and, where they differ, blends those in the shader too
      (on NVIDIA they match: blending them in the shader everywhere made the dungeon walk read
      its target 298,333 times and take 28% longer). All four runs pass on both GPUs and APIs.
    - Every pixel the software's: at the PSP's size without MSAA each triangle's vertices carry
      the triangle as `sw_tri` takes it, and the shader computes its barycentrics the same way
      (integer edge functions at the 7/16 sample point, times 1 / area) and colour, depth, fog,
      u, v and w from them in the same order; sprites take their u and v from the corner as
      the software does, and a division is rounded to nearest (the GPU's is only within 2.5
      ulp). What frames 9-11 (a colour on an exact half), 2, 15, 21 and 22 (texel edges a float
      apart) had left went, and every frame of the test is now the software's to the bit, on
      Direct3D 12 and Vulkan. Persona's scenes too: under `BPR_CHECK` the title, the hospital and
      a dungeon walk differ on no pixel, nor do their 1899 copy-backs (about 13 pixels each
      before).
    - Copy-backs: in a headless dungeon walk, all 980 GPU-to-VRAM copy-backs came from the
      script reading the screen (`settle` and `shot`), none from the game.

51. **Play-testing to SEBEC 4F** (2026-12-06). A live run from the SEBEC 1F save went up
    through SEBEC's floors to the save room on 4F, with random battles and menus on the way,
    and saved there. The run's presses, replayed as a scene (game-time waits from the live log, not
    `settle`), reach the same place.
    - Once in the live run, a battle opened with noise and streaks on its floor; the same
      battle in the replayed scene drew correctly. At a battle's start the routine at
      0x0886665C copies a framebuffer, picked by a counter's parity, to RAM for the floor and
      the opening effect. The guess is that the parity can point at the buffer not shown;
      not confirmed.
    - A second live run (2026-12-07, in a window, GPU renderer) went on from 4F through the
      SEBEC boss, the Deva System scene and the shift to the other world, to St. Hermelin's
      infirmary, the Velvet Room's first visit and a suspend that CONTINUE restored. Nothing
      was drawn wrong on the way, and the boss battle's floor was right. In a window the live
      input sets the pad every frame, so the keyboard does nothing until the run ends.
    - The Velvet Room has been tested (2026-12-08, same setup): spell cards from Contact,
      fusion and Take on Persona worked.

52. **Mods, anisotropic filtering, Linux and macOS packages, and Metal** (2026-12-09).
    - **Mods** (`src/mods_persona.c`, `src/vcdiff.c`, `src/io_persona.c`, `launcher/src/mods.rs`):
      - The launcher keeps each mod as a folder under `<home>/mods` (under RecompLauncher,
        `{data}/mods`, opened by its "Open Mods Folder" action). Mods are added from a folder,
        `.zip` or `.7z` (at most 8 GiB and 100,000 entries unpacked per mod); archive entries
        containing `..` or `:` are skipped and any folder
        containing `<home>/mods` is rejected. A lone top-level folder inside an added mod (ignoring
        `__MACOSX`) is lifted one level unless its name is a region or disc folder (`jp`, `jpn`,
        `japan`, `pal`, `eu`, `eur`, `europe`, `psp_game`, `usrdir`, `sysdir`, `sdata`, `pack`,
        `movie`). Mods are in the player's order (`Settings::mod_order`, since
        v0.3.1), then by folder name, ignoring case; disabled ones are listed in
        `Settings::mods_off`, and enabled folder paths are passed to the game in `PERSONA_MODS`
        (one UTF-8 path per line, first mod winning a file).
      - Because Persona reads the disc by sector (`disc0:/sce_lbn<lba>_size<n>`) rather than by
        path, `persona_mods_load` reads the ISO 9660 Primary Volume Descriptor at sector 16
        (offset 0x8000, `"CD001"`) and walks its directory tree (capped at depth 16, 4,096
        directories, 65,536 files, 16 MiB per directory) to map each disc path to its `(lbn,
        size)`, sorted by `lbn` with `;version` suffixes stripped.
      - Each mod folder is walked twice (depth cap 16; symbolic links and Windows junctions are
        passed over, so a folder linking to itself can't multiply the walk). The first walk (`find_packs`) collects
        folders holding `textures.ini` (up to 32 across all mods), skipping paths inside
        other-region folders; `src/main.c` passes these to `bpr_backend_texture_packs` ahead of
        `PERSONA_TEXTURES` / `ms/PSP/TEXTURES/ULUS10432`. The second walk (`use_file`) skips files
        inside those texture-pack folders and any path with a directory named `jp`, `jpn`, `japan`,
        `pal`, `eu`, `eur` or `europe` (ASCII case-insensitive).
      - Replacement files match the disc table by basename (ASCII case-insensitive), choosing the
        unique file sharing the most trailing path components (`parts_in_common`); ties and files
        already claimed by an earlier mod are skipped.
      - `.xdelta` and `.vcdiff` patches are decoded by `src/vcdiff.c` (RFC 3284 default code table,
        `VCD_SOURCE` and `VCD_TARGET` windows, xdelta3's window flag `0x04` per-window Adler-32
        checksum; output capped at the disc file's size rounded up to a sector plus 1 MiB, since the
        game reads no further, and at 1 GiB without a caller's cap; secondary compression and custom code tables rejected; covered
        by `test_vcdiff`). The target name comes from xdelta3's application header (`source` field)
        or falls back to the patch's basename without its extension. Matching disc files are ranked
        by trailing path components shared with `<patch folder>/<source>` (top 16 kept) and tried
        in order against the original ISO bytes; a patch for another region fails its Adler-32
        check and is skipped. Successful patches keep their output buffer in memory.
      - Indices of modified non-empty files are stored in `g_changed` by `lbn`. On an LBN open,
        `persona_mods_open` binary-searches `g_changed` for the file covering `lbn`; `io_persona.c`
        serves reads from the patched buffer or host file at `(lbn - file.lbn) * 2048 + pos`,
        zero-padding reads past the end of a shorter mod file up to the game's requested window
        size. The game cannot apply mods that alter `EBOOT.BIN`, because the executable is
        recompiled ahead of time during setup; since item 56 the launcher applies them before it
        recompiles.
    - **GPU renderer default, anisotropic filtering and settings** (`src/main.c`,
      `launcher/src/home.rs`, `launcher/ui/app.js`, `launcher/recomplauncher.json`):
      - The launcher removed the renderer toggle and always sets `PERSONA_RENDERER=baiser`. In
        `src/main.c`, if `bpr_backend.init(480, 272)` fails, the port logs
        `persona: no GPU backend, drawing in software` and falls back to psprecomp's software
        renderer.
      - `PERSONA_ANISOTROPY=<2..16>` calls `bpr_backend_anisotropy`, wired to a new Graphics and
        RecompLauncher setting (Off = 1, 2×, 4×, 8×, 16×; off by default).
      - `home::load` parses `settings.json` as a JSON value and converts string values (`"4"`,
        `"true"`) to numbers and booleans according to
        `Settings::default()`, while `#[serde(default)]` ignores removed or unknown keys (such as
        v0.1.0's `renderer`) instead of resetting the file.
      - In `PERSONA_BAISER` builds, `PERSONA_LIVE`'s `shot` also writes `live_NNN_gpu.ppm` from
        `bpr_backend_screenshot` at the GPU's resolution beside the 480x272 VRAM capture.
    - **Shared runtime, Linux and macOS packages, and exporting `psprecomp`** (`CMakeLists.txt`,
      `cmake/persona_runtime.c`, `launcher/scripts/setup-kit.sh`,
      `.github/workflows/release-unix.yml`, `launcher/src/setup.rs`, `launcher/src/lib.rs`):
      - Host sources were split into the `persona_host` object library so CMake builds the host,
        `allegrexrecomp` and tests without `generated/` (`PERSONA_HOST_ONLY`), used by
        `.github/workflows/ci.yml` on Windows, Linux and macOS.
      - `-DPERSONA_RUNTIME_SHARED=ON` enables position-independent code and links `baiser`,
        `baiser_prims`, `baiser_deps`, `SDL3::SDL3-static`, `avcodec` and `avutil` into one shared
        library (`libpersona_runtime.so` on Linux, `libpersona_runtime.dylib` on macOS, linked as
        C++ via `cmake/persona_runtime.c`) so the `zig cc` shipped in the setup kit links only C on
        the player's machine, without a C++ library or Apple's SDK. Linux pulls the archives in
        with `-Wl,--whole-archive` and `-static-libstdc++ -static-libgcc`, and builds FFmpeg 4.4.5
        with `--enable-pic --disable-x86asm --disable-inline-asm` (x86 inline assembly is not PIC).
        macOS uses `-Wl,-force_load`, `-undefined dynamic_lookup`, `INSTALL_NAME_DIR "@rpath"` and
        deployment target 11.0.
      - `libpsprecomp.a` remains statically linked into the `persona` executable so the generated
        code, host and `libpersona_runtime` share one copy of psprecomp's global state. Because
        `libpersona_runtime` calls psprecomp functions that neither the game nor `persona_host`
        references directly, both `CMakeLists.txt` (`ENABLE_EXPORTS ON`) and `setup-kit.sh` link
        all of `libpsprecomp.a` into `persona` and export its symbols: `-Wl,--whole-archive` with
        `-Wl,--export-dynamic` and `-Wl,-rpath,$ORIGIN` on Linux; `-Wl,-force_load` with
        `-Wl,-rpath,@executable_path` on macOS.
      - `setup-kit.sh` targets `x86_64-linux-gnu.2.35` and `aarch64-macos.11.0` (zig 0.17.1) and
        lists `libpersona_runtime` under `build.json`'s `copy`, which `launcher/src/setup.rs`
        copies beside `persona`. `setup_dir()` finds the kit beside the executable, in
        `../lib/Persona/setup` (AppImage) or in `../Resources/setup` (macOS `.app`).
      - `release-unix.yml` builds on `ubuntu-22.04` (glibc 2.35) and `macos-latest` (Apple Silicon,
        macOS 11.0), runs a link check compiling and running a stub `psp_recomp_register` through
        `build.json` to verify `libpersona_runtime` loads, packs `Persona-x86_64.AppImage`
        (repacked with `recomplauncher.json` at its root and re-signed) plus a RecompLauncher
        tarball on Linux and `Persona-macOS.app.tar.gz` (ad-hoc signed, `signingIdentity: "-"`)
        plus a RecompLauncher zip on macOS, and adds `linux-x86_64`, `linux-x86_64-appimage` and
        `darwin-aarch64` to `latest.json`. `self_updating()` in `launcher/src/lib.rs` enables
        in-place updates for the AppImage (`APPIMAGE` set) and `.app` (`Contents/MacOS`) when not
        started by RecompLauncher.
      - The build jobs are read-only (`contents: read`, checkouts without stored credentials); only
        the publish job, which runs no build code, may change the release. The Tauri CLI that signs
        the updater files is pinned to 2.12.4 by `launcher/package.json` and `package-lock.json`
        (`npm ci --ignore-scripts`), so a new npm release can't reach the signing key.
      - On Windows, `launcher/src/install.rs` now creates shortcuts through COM `IShellLinkW` and
        `SHGetKnownFolderPath` instead of PowerShell `WScript.Shell`, which corrupted paths outside
        the ANSI code page.
    - **Metal backend and macOS GPU tests** (`.github/workflows/release-unix.yml`):
      - `release-unix.yml` checks out `BaiserPortableRenderer` at a release tag (v0.3.4 as of the
        port's v0.3.8; v0.1.0 was the first with a Metal backend), so Apple Silicon Macs draw on the GPU
        rather than falling back to software.
      - Because GitHub's macOS runners have a GPU, the macOS job in `release-unix.yml` runs the
        full `ctest` suite—including all four `bpr_features` GPU runs (`bpr_features`,
        `bpr_features_written`, `bpr_features_2x`, `bpr_features_msaa`) on Metal—while Linux
        runners still run `ctest -E bpr_features`.

53. **RetroAchievements, casual mode** (2026-12-10). RetroAchievements lets recomps and decomps use a game's
    existing set in casual mode without asking (its forum, topic 38675, 2026-12-05): casual only, the set as it is,
    and a User-Agent of the game's own. The RecompAchievements SDK (`external/RecompAchievements`, e4646fb, with
    rcheevos 12.5) does all three; src/ra_persona.c drives it.
    - **Memory.** rcheevos's PSP map is kernel RAM 0x00000000-0x007FFFFF at 0x08000000 and user RAM
      0x00800000-0x01FFFFFF at 0x08800000, one block from 0x08000000, the same as psprecomp's `psp_mem.ram`.
      The rules read it straight; no address translation.
    - **Which game.** rcheevos hashes the ISO's `PARAM.SFO` and `SYSDIR/EBOOT.BIN` (the encrypted one): the US
      disc gives `105fbe4883e86f6d5cd5c03ddd530fb1`, RetroAchievements' game 3891, set 109: 119 achievements, 118
      active in rcheevos 12.5, no leaderboards.
    - **When.** `rl_ach_frame` runs from the vblank gate (src/hle_persona.c) on a timer of its own, at most once
      per 1/59.94 s, as an emulator checks once a vblank. Guest threads take turns, so no game code runs while the
      rules read memory. Headless runs leave it off, so they repeat exactly.
    - **Sign-in.** `persona --ra-login <folder>` takes the user name and password on stdin and keeps only the token
      (`retroachievements.json`); the launcher's Achievements screen runs it. The SDK refuses to start without a
      memory reader even for this, so it gets the same one, which reads nothing with no game loaded. A play run
      turns RetroAchievements on when the save root holds that file.
    - **Popups.** Notices go to a second, smaller panel of the dialogs' overlay (src/overlay_persona.c) in the
      top right corner, painted into each frame the game shows for a few seconds; all notices also go to the log.
    - **Mods** that replace or patch disc files (`persona_mods_changed_files`) hold the rules; texture packs don't.
      Since item 56, EBOOT and disc mods built into the game hold them too (the launcher sets `PERSONA_BUILT_MODS`).
    - **Tested** on Windows: sign-in, the token sign-in at start, the set loading ("0 of 118") and its popup in a
      windowed run, and unlocks in play. Linux and macOS are not tried yet.

54. **Dungeon encounter steps** (2026-12-11). A dungeon's random battles wait for a step countdown, the byte at
    `[0x08CCBD5C]+0x38` (the one `tools/live.py noencounters` holds). Two places, 0x0885D514 and 0x0885DDCC, load it
    from a table of one byte per dungeon area (the u16 at `+0x24`, 38 entries) at 0x08A92AFC, image offset 0x28EAFC
    (0x28EBBC in the decrypted EBOOT's file). The US table holds 9 to 12, with two areas at 0. Once the countdown is
    0 the game rolls on every step. Megaflan's Persona Encounter Mod (romhacking.net hack 6599) rewrites this table
    in the decrypted EBOOT with 2, 4, 6, 8 or 0.5 times the values, which leaves the roll as it was.
    - **In the port.** `PERSONA_ENCOUNTER_STEPS=<percent>` (src/main.c) scales the table in memory once the image
      is placed: each non-zero byte times the percentage, rounded, kept within 1 to 255. The launcher's Options
      screen sets it ("Dungeon battles": ×½, Normal, ×2, ×4, ×6, ×8). Nothing of the mod is used, only the
      location and the idea; the city map's encounters (a float step length at 0x08A5DBF8) are not part of it.
    - **Tested** at 200 % in SEBEC 1F (area 8, 12 steps in the game): the table read back doubled (18 to 24), and
      the countdown started at 24 when the next battle began.

55. **Dungeon frame rate** (2026-12-12). Every game frame waits a vblank in the frame function at 0x0880582C
    (`sceDisplayWaitVblankCB` at 0x08805854). A dungeon frame sets the word at 0x08AF5828 (0x0880535C) and, at the
    end, waits a second vblank (0x0880595C) when both of its frame-time measures (0x08AF5810, 0x08AF5814) are under
    100. The measure includes that second wait, so dungeon frames alternate one and two vblanks: about 40 a second,
    uneven (logged in SEBEC 1F: 1 2 1 2 ...). The game moves a set step per frame, so the frame rate is the walking
    speed. Quantum_Dog's Persona 1 FPS mod (GameBanana 534851) rewrites those 56 bytes of the EBOOT for 20, 30
    (steady) or 60 frames a second.
    - **In the port.** `PERSONA_DUNGEON_FPS=20|30|60` (src/hle_persona.c) gives each frame with the flag set 3, 2
      or 1 vblanks at the first wait and skips the second; unset, the game paces itself. The launcher's Options
      screen sets it ("Dungeon frame rate"). Nothing of the mod is used.
    - **Tested** in SEBEC 1F, headless: vblanks between dungeon frames read 1 2 1 2 unset, and 1, 2 and 3 every
      frame at 60, 30 and 20; a five-cell walk ended on the same cell at 60 and 20.
    - **Where the flag is on.** Its one setter is the call at 0x08854C08, in the dungeon's walking loop. Counted
      per 60 frames at 60: on for every frame while walking in SEBEC 1F, off in battle (and its results screen),
      in the dungeon's Command menu and on the city map, which keep their own pace (60 frames in 60 vblanks).
    - **With PSP timing**, still in SEBEC 1F: 90 vblanks per 60 dungeon frames unset (the same as without it), and
      60, 120 and 180 at 60, 30 and 20.
    - **With in-between frames** (GPU renderer, `PERSONA_CAMERA_LOG`): a walk with turns had all 124 camera checks
      exact at every setting, the step and turn motion per game frame being the same at any rate. The renderer
      times its frames in between from the measured gap between game frames (4 to 100 ms), which covers 20 a
      second. How it looks on a display above 60 Hz is not checked.

56. **Build-time mods** (2026-12-12). Mods that patch the EBOOT or the whole disc image are applied by the launcher
    while it builds the game, before allegrexrecomp turns the EBOOT into C (`launcher/src/setup.rs` `apply_mods`,
    `launcher/src/xdelta.rs`). The game skips these patches when it loads mods (src/mods_persona.c `built_in`).
    Both sides sort an `.xdelta` or `.vcdiff` patch the same way (`launcher/src/mods.rs` `patch_kind`). They take
    the source file name xdelta3 stored in the patch, or, when it stored none, the patch's own file name without
    its extension, in lower case. A name ending in `.iso` makes a disc patch; a name containing `eboot` makes an
    EBOOT patch. Any other patch is for a single disc file, which the game applies itself (item 52).
    - **Rebuilds.** Each setup writes `game/mods.txt`: one line per built-in patch, with its path, size and
      modification time. The launcher compares it with the build-time patches of the mods now switched on. When
      they differ, the game counts as not set up and cannot start, and the Mods screen shows "Build again". That
      button builds from the copy of the disc image (`game/Persona.iso`) an earlier setup kept.
    - **PPSSPP's decrypted EBOOT.** PPSSPP's "Dump decrypted EBOOT.BIN" decrypts in place. Its file is the ELF
      (3,836,128 bytes) followed by the encrypted EBOOT.BIN's own bytes from that offset to the end, 3,836,464
      bytes in all. `launcher/src/eboot.rs` `decrypt_whole` builds the same bytes, so a patch made against
      PPSSPP's dump fits.
    - **EBOOT mods.** The EBOOT mods on GameBanana (Weaksona, for one) are made against the disc's EBOOT.BIN as
      extracted, still encrypted: Weaksona's readme says to extract it with UMDGen, patch it and put it back. The
      file the patch produces is a decrypted ELF. The PSP patches of the Persona 1 FPS mod also apply cleanly to
      the encrypted EBOOT.BIN. So `apply_mods` tries a mod's EBOOT patches on a disc mod's EBOOT, decrypted and then
      encrypted, when a disc mod is on (a mod's variant for it is the one to use), then on the disc's own EBOOT,
      decrypted and then encrypted. The first patch to fit is the mod's; each of its other patches is then tried
      on that result, which keeps a follow-up made for its own first patch, and alternatives simply don't fit. An output that starts `~PSP` is
      decrypted; one that is not an ELF then stops the setup. After relocation the image must still be exactly 0x0051484C
      bytes, the size the game checks at start (src/main.c `IMAGE_SIZE`), or the setup stops.
    - **Disc mods.** Music Restoration (USA v2.3 Update 2) is a 605 MB patch of the whole disc image, made against
      the Redump image of the US disc. It adds `sdata/bgm44.at3` to `sdata/bgm169.at3` (126 files), changes
      `sdata/bgm43.at3`, `pack/E0.BIN`, `E2.BIN`, `E3.BIN` and `ICON0.PNG`, and puts a decrypted EBOOT.BIN on the
      disc. Disc patches run first, each on the output of the one before. Each output must be at least as long as
      the volume size in its ISO 9660 primary volume descriptor (`setup.rs` `iso_whole`): a patch cut short at a
      window's end would otherwise leave a short image that still passed every checksum. The final image is kept
      as `game/Persona.modded.iso`, and the launcher starts the game with it (`launcher/src/play.rs`). Its EBOOT,
      decrypted, counts as the disc mods' EBOOT change in the combining below.
    - **Combining EBOOT mods** (2026-12-12). Each patch checks the EBOOT it produces against an Adler-32 sum, so a
      patch applied on top of another mod's EBOOT fails, and EBOOT mods made from the original could not be used
      together. Now each mod's EBOOT patch is applied on its own to the EBOOT it fits, and `setup.rs` `merge`
      combines the results byte by byte against the original, up to the ELF's end (what follows it depends on how
      the EBOOT was decrypted, and the build cuts it off). Changed bytes less than 16 apart count as one change.
      Mods are taken in the Mods screen's order (`mod_order`); the disc mods' EBOOT ranks at the highest of them.
      An earlier mod owns every byte of its changes, the unchanged ones between included. A later change goes in
      unless, within it or less than 16 bytes from it, a byte an earlier mod owns would differ (two mods' halves of
      one 4-byte instruction count): then that change of the later mod is left out, and the pair is written to
      `game/mod-conflicts.txt`, which the Mods screen shows. The same change made by two mods is no clash. A lone EBOOT is taken as it is; two of different lengths stop the setup. Built: Weaksona with the FPS
      mod's 60 fps patch, no clash (booted to SEBEC 1F); Music Restoration's disc patch with Weaksona and the
      FPS mod's patch made for Music Restoration's EBOOT, no clash; the FPS mod's 60 fps and 30 fps patches as two
      mods, a clash the first in the order kept. Bytes that don't overlap can still disagree in what they do (one
      mod rewriting a function another hooks); the merge can't see that.
    - **Disc files by name.** Music Restoration's EBOOT opens disc files by name (`datapack.bin`, `pack/*.bin`,
      `sdata/*.at3`); the original EBOOT uses only `sce_lbn` paths. Before by-name lookup existed, that EBOOT
      retried opening `datapack.bin` forever at boot. `persona_mods_disc_file` (src/mods_persona.c) finds a named
      file in the table of the ISO 9660 directories the mods code reads at start, with or without mods, and
      `io_persona.c` serves it from the ISO. (Until 2026-12-16 `io_persona.c` had a second ISO 9660 reader,
      `disc_file`, which walked the directories on every open.) With it, SEBEC 1F streams `sdata/bgm141.at3` through sceAtrac,
      where the original game plays sequenced music.
    - **Alternatives.** A mod may ship several patches of which only one fits a given copy: one per region, or,
      in Music Restoration's archive, an EBOOT patch that only updates an older install beside the full disc
      patch. A patch made for another file fails xdelta3's per-window Adler-32 checksum and is skipped. A mod
      counts as applied when at least one of its patches fits; a mod none of whose patches fit stops the setup,
      since the player would otherwise play without it. Patches that all fit the same file are a choice instead:
      the Persona 1 FPS mod has one EBOOT patch per frame rate (20, 30, 60), and without a pick the first in
      path order would win. Where a mod has more than one patch of the same kind, the Mods screen lists them and
      the pick is kept in `settings.json` `mod_patch` (mod name to the patch's path in its folder); setup then
      builds in only that one (`mods.rs` `chosen`). With no pick, or a pick whose file is gone, all are tried in
      order as before. One pick per mod: a mod with alternatives for both the EBOOT and the disc decides only the
      picked one's kind.
    - **xdelta3's LZMA.** xdelta3's secondary compression stores each compressed section as its plain size, then
      an xz stream holding one block with one LZMA2 filter. The launcher reads the xz headers itself and decodes
      the LZMA2 data with the dictionary capped at the section's plain size (at least 4 KB), so a header asking
      for a huge dictionary cannot make it allocate one. Limits: a window's output is at most 64 MB (xdelta3
      writes 16 MB by default); the source segment one window copies from is at most 256 MB, because the music
      patch copies from segments larger than 64 MB; a patched EBOOT is at most 64 MB and a patched disc image at
      most 4 GB.
    - **Why the checks.** An EBOOT mod's code is recompiled and runs natively with the player's account rights,
      not inside an emulator. The checks below keep a hostile EBOOT from reaching past the game:
      - Generated C. allegrexrecomp copies two strings from the ELF into comments in the generated C: the module
        name and the import library names. A patched EBOOT could close the comment and add C of its own. After a
        build with mods, every line that can hold these strings must have exactly the form `allegrexrecomp emit`
        gives it, or the setup stops (`setup.rs` `generated_plain`).
      - Guest paths. `sceIoOpen` and `sceIoGetstat` refuse a path with a `..` part or a `:` after the device
        (src/io_persona.c `inside_root`). Save names have `/`, `\` and `:` replaced, and a name of `.` or `..`
        changed, so a save stays in its own folder under SAVEDATA (src/savedata_persona.c `one_part`).
        `sceIoRename`, `sceIoDopen`, `sceIoDread` and `sceIoDclose`, which psprecomp maps to host paths and the
        game never calls, return "not found".
      - Consent. A mod with EBOOT or disc patches starts switched off. The player turns it on through a warning
        dialog, which adds it to `Settings::code_mods`; only mods that are both on and listed there are built in.
    - **Downloads** (`launcher/src/gamebanana.rs`, `launcher/src/hosts.rs`) use HTTPS only. A GameBanana file is
      checked against the MD5 GameBanana lists for it; a file with no MD5 listed is taken unchecked. Google Drive
      files come from `drive.usercontent.google.com` with `confirm=t` and have no check beyond TLS. MEGA files
      are decrypted (AES-128-CTR) and checked against MEGA's chunk MAC. When Drive or MEGA refuses, the launcher
      opens the link in the player's browser, watches the Downloads folder, and offers to add the newest finished
      file saved there after the link opened.
    - **Tested:** `cargo test --lib` (40 passed); two GameBanana installs, a MEGA file of 87,818,705 bytes and a
      Drive file of 585,532,325 bytes; headless setups with test patches, Weaksona and Music Restoration. The
      Music Restoration build booted, loaded a SEBEC 1F save and streamed `bgm141.at3`.
    - **Not tested yet:** Weaksona in a battle; play in a build with the FPS mod, beyond booting it to
      SEBEC 1F; the browser fallback (both direct downloads worked); clicking the GameBanana tab's buttons (the same functions were called directly).
      RecompLauncher has neither the GameBanana tab nor the warning dialog, so EBOOT and disc mods can be turned
      on only in the port's own launcher.

Open issues:
- Build-time mods (item 56): allegrexrecomp's relocation loop and decoder have not been fuzzed against hostile
  ELFs.
- Movies: only one movie at a time is modelled. (The decoder is drained at the end since item 47.)
- `sceAudioChangeChannelVolume` is ignored, and ATRAC streaming (`AddStreamData` into a
  partial buffer) is not modelled. Persona loads each track whole.
- A headless freeze (2026-12-04): opening Command > Skills right after escaping a battle with
  two party members knocked out hung one run (one host core busy, no frames). It did not happen
  again in four more tries. It may have been the lost-shot limit (item 28), which looks the same
  from outside; that run's log was overwritten, so this is not confirmed. If it comes back, the
  stall report (item 27) in a `-DPERSONA_TRACE=ON` build shows where the code loops.
- Renderer differences from PPSSPP (item 31): the filter and the mip level are chosen once per
  primitive, where PPSSPP chooses per 2x2 pixels (dithering added in item 36; mip levels are in
  psprecomp's `docs/RENDERER.md`, "Later GE features").
- GPU renderer (items 39, 40, 43, 44, 45): VRAM the CPU wrote stays at 480x272 detail when scaled.
  A mip level past 1024 texels and, past the target's stride, a primitive as wide as it, behind the
  eye or using depth of another stride are drawn by the software a primitive at a time (item 50),
  and a frame with one isn't drawn again by smoothing. With MSAA, what reads the target or
  depth reads their samples' mean
  at an edge, and a frame that repaints only part of its buffer isn't drawn again by smoothing
  (no copy of the picture before is kept). With
  software drawing on (`BPR_SOFTWARE`), texel reads are most of its cost.
- Texture packs (item 41): the dump also saves images caught half-loaded, which PPSSPP's dump
  skips (it re-hashes a changing texture less often).
- A battle's floor once opened with noise and streaks in a live run (item 51); not
  reproduced in a scripted run.
- Frames in between (item 42): a floor change in the dungeon (the first frame going up to 1F)
  is not predicted (blended; stairs are, since item 49), the HUD and minimap stay put during a
  predicted camera move, and outside the
  dungeon the blended picture runs one game frame late.

## Tool notes

- Ghidra 12.2 with the ghidra-allegrex plugin, run headless, decompiles Allegrex code. Useful
  alongside the recomp for naming and understanding code. VFPU code decompiles poorly.
- A portable PPSSPP with its WebSocket debugger works as a live reference (setup in running.md:
  Comparing with PPSSPP). With D3D11 and the software renderer, a screenshot is a VRAM read. Add
  breakpoints before `game.reset`, use only one debugger connection, and don't kill PPSSPP
  during graphics startup.

## Host tools

- Python 3, CMake, Git, 7-Zip.
- clang alone has no Windows SDK or linker libs. A Windows build needs VS 2022 Build Tools
  (C++ workload) or an LLVM-MinGW toolchain.
- PPSSPP is the reference emulator, useful for checking behaviour.

## Decrypting EBOOT.BIN (the first blocker)

1. **PPSSPP**: Settings → System → Developer tools → "Dump decrypted EBOOT.BIN on game boot",
   then boot the ISO once. Easiest route, and gives a known-good ELF. From PPSSPP's source
   (`Core/System.cpp`, `DumpFileIfEnabled`): the file goes to the sys `DUMP` directory, named
   `<discID>_<name>`, likely `ULUS10432_EBOOT.BIN`. It is **not rewritten if the file already
   exists**. It is the decrypted image before relocation, which is what the recompiler needs. The
   folder is `PSP/SYSTEM/DUMP` under the memstick (building.md: Setup).
2. **pspdecrypt** ([John-K/pspdecrypt](https://github.com/John-K/pspdecrypt)): build it from source
   and run it on `EBOOT.BIN`. Fully scriptable, but needs a working C++ toolchain first.

Once the ELF is dumped, run [tools/analyze_elf.py](../tools/analyze_elf.py) on it
(`python -I tools/analyze_elf.py <elf>`): ELF type, module info, imported NIDs per library,
VFPU/FPU share, indirect jumps. That sizes the job before committing to a framework.

## Proposed approach

1. Decrypt the EBOOT, then analyze the imports and opcode mix.
2. Use psprecomp (MIT) as the recompiler; check its function coverage on this ELF.
3. Runtime: start from psprecomp's HLE. The host pieces it lacks (GPU backend, ATRAC3, PSMF,
   audio output) are where most of the work will go. psprism has them but is GPL-3.0: its code can
   be reused only if this project is GPL-3.0 too. Decide that before copying anything.
4. First milestone: boot to the title screen (`pack/title/title.bin`), with PPSSPP as the reference.

All four steps are done: the title screen came in item 10. The project is MIT-licensed and uses
no code from psprism. ATRAC3, PSMF and audio output are in `src/` (items 15-16), the GPU
renderer is BaiserPortableRenderer (item 39).
