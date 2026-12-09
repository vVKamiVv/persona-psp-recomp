# Changelog

## v0.1.0 (2026-12-09)

The first release: a launcher that builds the game from your own copy and starts it.

- **Launcher.** `Persona-Setup.exe` installs Persona for the current Windows user (no administrator rights), with
  Start menu and desktop shortcuts and an entry in Installed apps, and updates itself from GitHub releases with a
  signed update. The installer and uninstaller have a look of their own, the moon and a golden butterfly.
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
