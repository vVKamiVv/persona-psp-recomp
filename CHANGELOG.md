# Changelog

## Unreleased

### Fixed

- **The list of third-party software is complete again.** `THIRD-PARTY.txt` now names every library the launcher uses
  directly, the licences of the rest, and what differs on Linux and macOS. The full licence texts now come with it:
  those of the libraries in the setup kit's `lib` folder, those of the launcher's Rust packages in `RUST-LICENSES.txt`.
  The Linux AppImage has the licences of all the Ubuntu libraries inside it.
- **The installer shows the right size**, about 420 MB instead of 330.

## v0.3.8 (2026-12-27)

### Added

- **System requirements for RecompLauncher.** The game's RecompLauncher page now shows minimum and recommended
  specs for Windows, Linux and macOS, including the graphics API each system uses.

### Fixed

- **`.7z` mods with a file that points outside the mod's folder now install.** Such a file could stop the whole mod
  with a checksum error. It is now left out and the rest is installed, as with a `.zip`.

### Security

- **`.7z` unpacker updated** (`sevenz-rust2` 0.30.0). The old version had a known flaw that let an archive write
  outside its folder (RUSTSEC-2026-0624). The launcher checks every file name itself, so it was not affected.

## v0.3.7 (2026-12-24)

### Added

- **A Sound screen in the launcher**, asked for on GitHub (issue 3).
  - Volume sliders for everything together, the music, the sound effects and the movies.
  - A switch to turn off the echo the game puts on many of its sound effects.
  - A larger sound buffer, for when the sound crackles on a busy PC. Everything is then heard about a tenth of a
    second later.
  - RecompLauncher has the same settings.

### Fixed

- **Fewer gaps in the sound.** When the game was a little late with a piece of sound, a short silence came before
  it. Now it follows the last piece without a gap in most cases. The gaps were mostly in the sound effects.
- **Sound effects closer to the PSP's.** The music is unchanged.
  - Most effects are stored in low quality and used to come out harsh. They now sound smoother.
  - The echo the game puts on many of its effects can now be heard. Its timing and strength have not been checked
    against a real PSP yet.
  - Effects now rise, hold and fade the way they do on a PSP.
  - With all these changes, effects are about 4 dB quieter on average.
- **Mod names in any language.** A mod keeps the letters of its name when it is added. Before, Japanese, Cyrillic
  and accented letters were dropped, and a name with nothing else became "Mod". Mods already installed keep the
  name they have.

## v0.3.6 (2026-12-19)

- **Renderer 0.3.4.** On graphics cards whose blending rounds differently from the PSP's (such as AMD Radeon),
  see-through drawing above 1x scale no longer reads the picture back first. That extra work slowed cutscenes and
  menus at high scales, most of all on laptop graphics.

## v0.3.5 (2026-12-18)

- **Renderer 0.3.3.**
  - With In-between frames on, the extra frames drawn between the game's own no longer flicker. Menu text, the
    battle menu's cursor and help line, a line through the clouds on the city maps, the dungeon walls and the
    enemies in battle stay in place.
  - Sprites drawn above 1x scale no longer show thin lines at their edges.
  - At high settings (8x scale with 8x MSAA and a texture pack), the game no longer crashes when the graphics card
    falls behind, as it did when scrolling the Load Game list.
- **Linux.** The AppImage's folders, and those of the download RecompLauncher uses, can now be read by every
  user, so the launcher starts inside sandboxes such as Firejail.

## v0.3.4 (2026-12-18)

- **Renderer 0.3.0.** The GPU renderer moves to BaiserPortableRenderer 0.3.0. Texture packs now load from folders
  whose names have letters outside plain English (Japanese, accents, or a "–" or "’"), as mods installed under
  their GameBanana titles can have; before, such a pack was skipped. The texture pack chosen in the launcher can
  sit in such a folder too. A pack's files are read as untrusted: a file named outside the pack, or an image too
  large to load, is skipped with a line in the log. A minimized window no longer keeps a processor core busy,
  and unplugging the gamepad in use switches to another one.

## v0.3.3 (2026-12-16)

- **Mod updates from GameBanana.** Installing a new file from a page a mod already came from asks whether it is a
  newer version that replaces the old one, or another part to keep beside it. Before, a new version went in beside
  the old one, which kept winning.
- **Safer mods.** Adding two mods of the same name at once no longer deletes one of them. Replacing a mod that
  changes the game's code switches it off before its new files go in, so nothing is built in without a new yes.
  A mod folder renamed to plain characters keeps its place in the order and whether it was on.
- **RAR files.** GameBanana files that are RAR archives are refused before the download, and a RAR from a Drive
  or MEGA link is left in Downloads to unpack, not deleted.
- **One game at a time.** Play and Build are locked while the game runs, and Play while a build runs, so two
  copies can't write the same saves. The launcher also starts only one build at a time.
- **Saves.** A save replaces the old one in a single step, so a crash while saving no longer empties the slot.
  PPSSPP saves import from folders whose names use any language's letters, and a PPSSPP save folder without its
  PARAM.SFO is skipped instead of stored still encrypted.
- **Settings.** A damaged settings.json is kept as settings.json.bad instead of being replaced with the defaults
  without a word, and settings are written to the disk before the old file is replaced.
- **Music mods.** A music file with a bad header plays silence instead of crashing or freezing the game.
- **Messages.** A setup problem stays on the Setup screen until the next build, old error messages clear, and two
  disc-image mods that can't be combined are named as such.

## v0.3.2 (2026-12-12)

- **EBOOT mods together.** Mods that patch the game's EBOOT can now be built in together, such as Weaksona with
  the FPS mod, or either with Music Restoration. Each is applied to the EBOOT it was made for and their changes
  are combined. Where two change the same part of the game's code, the one higher on the Mods screen keeps it and that
  part of the other is left out; the Mods screen says which, and moving one above the other and pressing Build
  again swaps them.
- **Limit: combined EBOOT mods can still clash in play.** The launcher only sees two mods changing the same bytes.
  Mods that change different parts of the code can still disagree in what they do, for example one rewriting a
  function the other relies on, and the game may then misbehave or crash. If it does, switch one of them off.
- **Texture packs from Google Drive or MEGA links work again.** 0.3.1 named such a mod "Page – link" with an en
  dash, and the GPU renderer can't open a texture pack's files under a name like that, so the pack was skipped.
  New mod folders get names in plain characters, and reinstalling a mod renames its folder. To fix a pack
  installed with 0.3.1, delete it and install it again, or rename its folder to use a plain "-".
- **Short update notes.** The update message on the About screen lists only the headlines, with a link to the
  release, and scrolls if it is long: 0.3.1's full notes pushed the Update button out of the window.

## v0.3.1 (2026-12-12)

0.3.0 was built but never published; its changes are here, with the mod management that followed it.

- **Dungeon battles option.** The launcher's Graphics screen is now Options, with a "Dungeon battles" setting: the
  steps a dungeon walk takes before random battles can start, from half to eight times the game's 9 to 12. The
  idea comes from Megaflan's Persona Encounter Mod.
- **Dungeon frame rate option.** First-person dungeons run at about 40 frames a second, unevenly. The new "Dungeon
  frame rate" setting makes them a steady 30, the PlayStation original's 20, or 60, which also doubles the walking
  speed. The idea comes from Quantum_Dog's Persona 1 FPS mod.
- **GameBanana tab.** The launcher lists Persona's mods on GameBanana and installs the files a mod's page offers.
  Google Drive and MEGA links on that page download inside the launcher too. When Drive or MEGA turns the
  download away (a quota, a sign-in), the launcher opens the link in your browser; once the file is in your
  Downloads folder, an "Add" button puts it in Mods.
- **EBOOT and disc mods.** Mods that patch the game's EBOOT (its program) or the whole disc image (.xdelta or
  .vcdiff files) now work: the launcher builds them into the game during setup. Each one starts switched off.
  Turning it on shows a warning you must accept, because the mod's code runs on your PC with your account's
  rights. After switching one on or off, the game can't start until you press "Build again" on the Mods screen.
  A mod with several patches for the same file, such as one per frame rate, gets a list on the Mods screen to
  pick the one to build in; left on "Whichever fits", the first that fits your copy is used. A disc mod keeps a patched copy of the disc image beside your own, so it needs that much more disk space.
  RetroAchievements don't unlock while any of these mods is built in. Only this port's own launcher can turn
  them on; RecompLauncher can't.
- **Managing mods.** The Mods screen can delete a mod (its folder is removed for good, after you confirm) and
  sets the order mods are read in with arrows: where two mods change the same file, the higher one wins. Adding a
  mod that is already there asks to replace it rather than adding a second copy. Each mod shows what it changes
  and, for one from GameBanana, which page it came from and its version. The patch list shows file names, not
  folder paths.
- **GameBanana tab layout.** Mods show as cards with their pictures, all loaded at once, with a search box and
  categories. A mod's page shows its pictures, groups its files, its Google Drive and MEGA links and its older files,
  and marks what is installed; installing it again replaces the old copy. A file from a page that offers several
  is named after the file, not the page.
- **Maximize button.** The launcher window can be maximized from its title bar, or by double-clicking the bar.
- **Renderer 0.2.0.** The GPU renderer moves to BaiserPortableRenderer 0.2.0, which also draws on the GPU two
  cases it used to leave to the slower software path: a projected texture with a corner behind its projector,
  and a picture drawn past the width of its buffer. The game looks the same.

## v0.2.2 (2026-12-10)

- **Sharper 2D above 1x.** The title screen, the Atlus logo and in-game text no longer show thin lines at the
  edges of their pieces or blurred letters when the picture is scaled up, with or without anti-aliasing. The GPU
  renderer moves to BaiserPortableRenderer 0.1.2.

## v0.2.1 (2026-12-10)

0.2.0 for Linux and macOS: their builds stopped at a renderer test that expected the old anti-aliasing. The game is
the same as 0.2.0 on every system.

## v0.2.0 (2026-12-10)

- **RetroAchievements.** Sign in on the launcher's new Achievements screen, and the game's set on RetroAchievements
  runs in casual mode, with unlocks shown in a corner of the game. Only the sign-in token is kept, never the
  password. Mods that change the game's files pause achievements.
- **Faster updates.** After an update the game is built again from the disc image the launcher keeps, which now
  moves into the new build instead of being copied: no 0.8 GB copy and no room needed for a second one.
- **Anti-aliasing.** Thin vertical lines no longer run across movies and full-screen pictures with anti-aliasing on.
  The GPU renderer moves to BaiserPortableRenderer 0.1.1.

## v0.1.2 (2026-12-09)

Security fixes from a review of 0.1.1.

- **Safer releases.** The Linux and macOS builds now use a fixed, checked version of the tool that signs updates,
  and only the final upload step can change a release, so a compromised download can't publish a signed update.
- **Mods.** A broken or hostile mod can no longer fill your drive (an archive stops unpacking past 8 GB or 100,000
  files), make the game use gigabytes of memory (a patch's output is capped at the size the game reads), or hang
  the game at start (linked folders inside a mod are skipped).
- **Launcher.** Its zip library moves from version 2 to 9.

## v0.1.1 (2026-12-09)

- **Linux and macOS.** An AppImage for Linux (glibc 2.35 or later) and an app for Apple Silicon Macs (macOS 11 or
  later), with the same setup and self-update as on Windows. Both are new and not played through yet. Macs draw on
  the GPU through Metal.
- **Mods.** A new Mods screen adds mods from their .zip, .7z or folder and switches them on and off. Texture packs,
  replacement files and .xdelta patches work, as GameBanana's Persona mods come; mods that change the game's code
  don't.
- **GPU renderer by default.** The game draws with the GPU; the software renderer takes over when no GPU backend
  starts.
- **Anisotropic filtering.** A new Graphics setting (off, 2× to 16×) keeps floors and walls seen at a slant sharp.
- **System dialogs.** The save and load lists start on the slot the game asks for, show "Saving…" / "Loading…" and
  the "Save completed." / "Load completed." screens as on the PSP, and name the PSP's buttons.
- **Launcher.** Shortcuts work in folders with any characters in their names, settings written as text in
  `settings.json` load instead of resetting, and the Graphics and Saves rows no
  longer replay their animation on every click.

## v0.1.0 (2026-12-09)

The first release: a launcher that builds the game from your own copy and starts it.

- **Launcher.** `Persona-Setup.exe` installs Persona for the current Windows user (no administrator rights), with
  Start menu and desktop shortcuts and an entry in Installed apps, and updates itself from GitHub releases with a
  signed update. The installer and uninstaller have a look of their own, with the launcher's moon.
  Uninstalling keeps your saves and settings. A portable zip is the same launcher for RecompLauncher or for
  unzipping by hand.
- **Setup from your disc image.** Choose your `.iso` of the US release (ULUS-10432). The launcher decrypts the
  game's executable itself, recompiles it to C and builds the game on your PC with the compiler it ships (zig),
  in about a minute. Nothing from the game is downloaded or included. Through RecompLauncher, a decrypted
  `EBOOT.BIN` dumped by PPSSPP can stand in for the one on the disc. After a launcher update the game is built
  again from the copy of the disc image the launcher keeps, reusing what hasn't changed.
- **Graphics.** psprecomp's software renderer at 480×272 by default; the GPU renderer (BaiserPortableRenderer) adds
  resolution scale, anti-aliasing, smooth gradients and in-between frames for high refresh rate displays. PPSSPP
  texture packs for the game load unchanged; the Graphics screen chooses one or goes back to none.
- **Saves.** The launcher lists your saves; saves from PPSSPP can be imported.
- **Tested so far (2026-12-09).** Played from a new game through SEBEC into the other world's St. Hermelin, with the
  Velvet Room. The rest of the story has not been played yet.
- **psprecomp.** Thread-local storage now also works with clang and GCC targeting MinGW (the zig build): it used
  `__declspec(thread)`, which they ignore, so every thread shared one copy and the game crashed at boot.
