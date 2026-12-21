IRONMON 3DS - SETUP
===================

Pokemon on the top screen, the Ironmon Tracker on the bottom screen, and New Run making a
fresh Kaizo seed on the 3DS itself (no PC needed after setup).

You need: a 3DS with custom firmware (FBI or the Homebrew Launcher), and your own legally
dumped game ROM(s). No ROM is included, and none ever will be.

Games (USA versions): Emerald, FireRed, LeafGreen, Ruby and Sapphire, all with New Run.
- Emerald and FireRed use the official Ironmon Kaizo settings; LeafGreen uses the official
  FireRed Kaizo settings (there is no separate LeafGreen string).
- Ruby and Sapphire have no official Kaizo settings. They use the official EMERALD Kaizo
  settings plus Emerald's one-time boost step (unofficial: "Emerald settings").


1. COPY THE FILES
   Unzip ironmon-3ds-sd.zip to the ROOT of the SD card. You get:
     /ironmon/               the tracker, fonts, settings and an empty games folder
     /3ds/ironmon-3ds.3dsx   the app for the Homebrew Launcher

2. ADD YOUR GAMES
   Copy your ROM(s) into:
     /ironmon/games/
   Any file name works (for example Emerald.gba, FireRed.gba). Use clean ROMs, or ones with
   only quality-of-life patches (for example Faster Emerald / Faster FireRed): every Kaizo
   seed is made from these files.
   (Older setups with /ironmon/boot.gba keep working: that file counts as a game too.)

3. INSTALL (pick one)
   - .cia: copy ironmon-3ds.cia to the SD card and install it with FBI. It shows up as
     "Ironmon 3DS" on the HOME menu (it does not replace mGBA).
   - .3dsx: open the Homebrew Launcher and start "Ironmon 3DS".

4. START THE APP
   - One game: it starts straight away.
   - Two or more: a game picker appears. Tap a game (or use the D-pad and A). Each game
     continues its own current seed and attempt count.
   The first time you play Emerald, Ruby or Sapphire, the app makes that game's New Run
   Source ROM: it applies the official Emerald "boost" settings once and saves the result
   (Emerald: /ironmon/Ironmon-Tracker/quickload/Emerald Kaizo Source.gba,
   Ruby/Sapphire: /ironmon/setup/<Game> Kaizo Source.gba). This takes a little while and
   only happens once per game. FireRed/LeafGreen need no boost.
   The tracker is slow to load; give it time.

5. START A KAIZO RUN
   Press A + B + START, or tap "New run" on the right of the bottom screen and choose Yes.
   The game pauses while the seed is made (like Java on a PC), then the new seed starts.
   Every New Run makes a brand-new seed of the game you are playing, with the official
   Kaizo settings for that game.


GOOD TO KNOW
- Each game has its own New Run profile in the tracker (Settings > New Runs), set up
  automatically: "Emerald Kaizo (official)", "FireRed Kaizo (official)",
  "LeafGreen Kaizo (official)", "Ruby Kaizo (Emerald settings)",
  "Sapphire Kaizo (Emerald settings)".
- Seeds and randomizer logs are saved in /ironmon/Ironmon-Tracker as
  "<profile> AutoRandomized.gba" (+ .log); each New Run replaces that game's files.
  The tracker also keeps the previous seed as "<profile> PreviousAttempt.gba".
- The settings files are in /ironmon/setup (FireRed/LeafGreen/Ruby/Sapphire) and
  /ironmon/Ironmon-Tracker/quickload (Emerald). The PokeRandoZX.jar there is a placeholder:
  the 3DS runs a built-in port of Universal Pokemon Randomizer ZX 4.6.1, no Java.
- Team View: turn on "Show Team View" in the tracker's Setup settings, then use the "Team"
  button on the right of the bottom screen.
- /ironmon/tracker-host.log records how long each New Run took.
- To redo a Source ROM (e.g. a different base ROM): delete it (see step 4 for where) and
  start that game again.

Licenses: the Ironmon Tracker is MIT (Besteon). The randomizer port is GPL-3.0 (Universal
Pokemon Randomizer ZX by the UPR-ZX team and Dabomstew). mGBA is MPL-2.0 (endrift).
Fonts: Libre Franklin (OFL), DejaVu (see fonts/).
