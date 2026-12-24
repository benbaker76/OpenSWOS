
 OPENSWOS SETUP FOR AMIGAOS 4
 ============================

 OpenSWOS does not include Sensible World of Soccer's graphics, sound or
 team data. OpenSWOS Setup makes them, once, from a copy of the game you
 own. This one runs on the Amiga itself, with a MUI window, and makes the
 data the AmigaOS 4 version of OpenSWOS reads.

 You need at least one of:

 - the PC version of the game, for the graphics, sound, videos and
   commentary: the installed game's folder (GOG's, or any copy of one), or
   the PC CD or its image (.iso, .cue/.img/.bin)
 - the Amiga version: the two SWOS 96/97 floppies (.adf), a hard disk
   image with the game on it (.hdf), or a WHDLoad install (.lha)

 and, for everything the game can show, both. Optional:

 - the Atari Jaguar cartridge image (Sensible Soccer International
   Edition), 2 MB: .j64, .jag, .rom or .bin, for the Jaguar sprites. It
   must be the plain file: a .zip has to be unpacked first.
 - a SWOS 2020 install, for its pitches
 - World 2026-27 and Europe 1984-85: today's clubs and players, and a
   classic season. Each is a package of its own (OpenSWOS-World-2627.zip,
   OpenSWOS-World-8485.zip), a download from the window itself.

 The setup does not supply the game: it only converts the copy you own
 (the world packages are the one thing it can download). The PC version is
 on GOG (https://www.gog.com/en/game/sensible_world_of_soccer_9697):
 install it on another computer and copy its folder over, or use the CD.


 WHAT GOES WHERE
 ---------------

 Unpack the release into a drawer of its own, and keep it as it is: the
 programs find their files in the drawer they are in (PROGDIR:).

   SWOS             the game
   SWOSSetup        this setup
   swosdata         the same setup in a Shell, without a window
   setup/           the setup's own files   (needed by SWOSSetup)
   data/            including credits_icons.bmp   (needed by SWOSSetup)
   data_json/       the game's menus, settings and tactics
   mods/            the mods that come with the game
   grafs_arcade/    the pictures of the arcade's attract screen

 If setup/ and data/ are missing, SWOSSetup says so and makes nothing.

 What the setup and the game then write, in userdata/ inside that drawer:

   userdata/assets/      the game data this setup makes: data/, grafs/,
                         grafs_aga/, sound/, sound_dos/
   userdata/mods/        World 2026-27 and Europe 1984-85, as mods
   userdata/downloads/   the world packages you download
   userdata/save/        the game's saves
   userdata/SWOS.ini     the game's settings
   userdata/SWOS.log     what the game did (look here when something is
                         wrong, and send it with a report)

 Nothing is written to ENVARC:. Only unpacking a world's package uses T:
 for a while. To move the game, copy the whole drawer.


 USING THE SETUP
 ---------------

 Double-click SWOSSetup. The window has three steps. Do them in order, once.

 1. YOUR COPY OF THE GAME (on the left)
    "Add file..." takes one file: an .adf, .hdf, .lha, a CD image, the
    Jaguar cartridge, or a world's .zip. "Add folder..." searches a folder
    and every folder inside it, and finds the PC game, a SWOS 2020 install
    and any of the above in it: use it on the drawer where you keep your
    game files. The list shows what was found, the Amiga game's season,
    whether the PC game's commentary is there, and, under "What will be
    made", every part with [x] (it will be made) or [ ] (what it needs).
    "Clear" starts the list again. A search can be stopped with "Cancel".

 2. WORLDS (optional, on the right)
    World 2026-27 is today's football: the clubs, players and competitions
    of the 2026-27 season (the SWOS 96/97 Mod, by Davide Lorigliola).
    Europe 1984-85 is another. The game plays 96/97 until you turn a world
    on, in the game: OPTIONS, then WORLD. The two buttons download a
    package and add it to the list. They are greyed out when the Amiga is
    not online, or AmiSSL is not working (see PROBLEMS). With a package you
    got in another way, use "Add file...".

 3. WHERE THE DATA GOES, AND MAKING IT
    The data goes to PROGDIR:userdata/assets unless you "Choose..." another
    place. "Install worlds as mods" puts the worlds into a mods/ drawer
    beside it, where the game looks for them; leave it ticked. Then press
    "Make game data". The gauge and the log show how it goes; it takes a
    few minutes, longer on a slow Amiga. When "The game data is made"
    appears, start SWOS.

 You can run it again at any time, for example to add a world or the
 Jaguar sprites later: it keeps what it made before, and starts with the
 sources it was last given.

 The Project menu has "About..." and "Quit".


 WHAT EACH SOURCE MAKES
 ----------------------

   Amiga disks, .hdf or .lha  the Amiga graphics, sound and music, the loading
                              screens; both disks are needed. The teams too,
                              of the season the game has (96/97 for the
                              original disks)
   PC game or CD              the PC graphics, sound and video, the AGA menus,
                              pitches and credits, and the teams when there
                              are no Amiga disks
   Jaguar cartridge           the Jaguar sprites (the PC game too)
   SWOS 2020                  its pitches
   World packages             the worlds, as mods
   Moon demo disk (Amiga Action 65)
                              the Moon Soccer mod

 The PC commentary is on the GOG install (its SFX folder) and on the PC CD
 (or its image). A PC folder installed from the CD does not have it, and
 the floppy version has none. The window says "PC commentary: found" or
 "not found".

 Not read: the GOG installers themselves (.exe, .sh, .dmg). Install the
 game first, on another computer, and give the setup the folder.
 The Amiga .lha for other seasons (16/17, 25/26) are taken as the Amiga
 game, shown as "an unknown season".


 FROM THE SHELL
 --------------

 swosdata does the same without a window:

   swosdata --scan FOLDER                 what it finds there
   swosdata --scan FOLDER --out ASSETS    make the data in ASSETS
   swosdata --installed ASSETS            what an earlier run made

 The programs ask for a 1 MB stack themselves.


 PROBLEMS
 --------

 "Nothing can be made yet": add your game first (step 1).

 "The setup's own files are missing": the setup/ and data/ drawers must be
 in the drawer SWOSSetup is in.

 Downloads are greyed out: the log says why. The Amiga must be online (a
 network interface up), and AmiSSL 6 must be installed, with its
 certificates (AmiSSL's own "AmiSSL:" assign). Without the certificates
 the package's site cannot be checked, and nothing is downloaded. The
 window looks again whenever you click on it, so connecting meanwhile is
 enough. Or download the .zip on another computer and use "Add
 file...".

 The game does not start, or something is missing in it: look at
 userdata/SWOS.log, and send it with a report. SWOS.log is made again each
 time the game starts.

 The game needs a good amount of memory and a fast processor: it runs
 slowly under emulation. A 60 Hz screen shows 50 Hz play with a little
 judder.

 Found a bug? Please report it at github.com/walkero-gr/OpenSWOS/issues
 with what happened, the version (Project, About...) and SWOS.log.


 "Sensible World of Soccer" (C) 1994-97 Sensible Software. OpenSWOS is a
 fan project and is not affiliated with Sensible Software or its current
 rights holders. World 2026-27: data by the SWOS 96/97 Mod's authors.
