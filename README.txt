realpawns
=========

A rift pawn progression mod for Dragon's Dogma: Dark Arisen.

Pawns you hire from the rift normally stay as they were made: they earn
no Discipline, you can't teach them skills, and whatever you change on
them is gone the next time you hire them. With realpawns every pawn you
hire grows while it travels with you and levels up. The ones you want to
keep, you give a Wakestone: the pawn becomes your own copy, which
remembers all of it.


FEATURES
--------

- Hired pawns grow. Every pawn you hire earns XP and Discipline and
  levels up while it is in your party. It keeps that for as long as it
  stays; once it leaves (dismissed, or lost after dying), hiring it again
  brings back the pawn as the rift made it.
- A Wakestone keeps a pawn. Give a hired pawn a Wakestone and use it
  from the pawn's inventory: the pawn becomes your clone, with its own
  rift id, and the Wakestone is used up. The original stays in the rift
  exactly as it was, so others can still find it, and you can even hire
  it again (and keep that one too, with another Wakestone). This works
  for any hired pawn: official rift pawns, story pawns such as Rook, and
  online pawns, whose copy becomes an offline pawn. For a pawn that is
  already a clone, the Wakestone stays greyed out.
- A Wakestone copies your main pawn. Use one from your main pawn's
  inventory and the next save stores a copy of it as a new clone. Your
  main pawn stays exactly as it is; the copy turns up in the level
  search at its level, so you can hire it as a support pawn, in this
  playthrough or a later one. Until the game saves, a second Wakestone
  stays greyed out (quitting without saving undoes it, Wakestone
  included).
- Clones remember. Each time the game saves, a hired clone's level, XP,
  stats, gear, learned and equipped skills, augments, vocation ranks,
  Discipline, inclination and bestiary knowledge are stored. When you
  meet it again, in the level search, your favorites, your history or
  the rift's own selection, it has all of that. That holds in a new
  playthrough too, and across save files.
- Pawns level up. Hired pawns gain XP the way your main pawn does:
  quickly while they are behind you, slowly or not at all once they are
  far ahead. Their stats grow with their current vocation, as the main
  pawn's do.
- Found at their own level. Searching the rift by level lists your
  clones saved at that level first; the rest of the list is the usual
  rift pawns. A clone that has levelled up turns up under its new level.
- What you see is what you hire. Stored progress is applied when the
  rift builds its pawn list, so the preview, searching by skills, the
  hire cost and the pawn you hire all agree.
- Discipline for support pawns. Hired pawns earn Discipline and vocation
  rank from kills, just like your main pawn.
- Skill lessons for support pawns. The inn's skill screen gets tabs for
  your hired pawns, so you can spend their Discipline on new skills and
  choose which skills they use.
- Starting skills. Rift pawns are created without the free skills a
  vocation starts with (such as the Fighter's Blink Strike), so their
  upgrades could never be learned. realpawns gives every rift pawn the
  starting skills of every vocation, like a character who has tried
  them all. Skills you normally buy with Discipline are not given away.
- Vocation change for support pawns. On the vocation screen the pawn
  tab steps through every pawn in your party: switch to it as usual
  (Ins / PgUp, or LB / RB), then press again to go from the main pawn
  to each support pawn in turn. Each pawn changes vocation with its own
  rank and Discipline. The usual level requirement applies (advanced
  vocations from level 10).
- Use items from any pawn's inventory. Use is no longer greyed out in
  your main pawn's and your support pawns' inventories, and the item
  acts on the pawn that carries it, as if it had used it itself:
  curatives heal it, cures and buffs apply to it, and specialty arrows
  are readied by it (only while it holds a bow). Quest and DLC items
  that only you can use stay greyed out.
- Inclination elixirs for any pawn. The nine inclination elixirs
  (Scather's to Acquisitor's) and the Neutralizing Elixir work the same
  way: they act on the pawn that carries them, so you can steer a
  support pawn's inclination too. Used from your own inventory they
  still go to your main pawn, as before.
- Gear for support pawns. Gear you take off a support pawn stays in its
  inventory instead of being sent away when you close the equipment
  menu, and the "Removing this equipment will send it away" prompt is
  skipped. Support pawns can equip, be given, and withdraw from storage
  gear they normally refuse: upgraded gear (such as 3-star or
  dragonforged) and restricted item types, which include the elixirs
  above. Vocation rules still apply: a pawn can't equip gear its
  vocation can't use. Barroch's upgrade screen gets pages for your
  support pawns too, as the smiths' does.
- Configurable. Four switches in realpawns.ini: persist, pawn
  progression, pawn items and pawn gear.
- Reversible. All changes are made in memory while the game runs. Remove
  realpawns.dll and the game goes back to its stock behaviour. Progress
  already earned stays in your save, as it would after a normal hire.


REQUIREMENTS
------------

- Dragon's Dogma: Dark Arisen on PC, GOG release. Linux with Wine /
  Proton works too.

  The Steam release isn't supported yet. realpawns checks the game code
  before changing anything; on another build it changes nothing and
  logs why in realpawns.log.

- dinput8, which loads add-on DLLs into the game:
  https://github.com/istvan-sipos/dinput8

- Not together with pawnlib-offline or pawnitems. realpawns changes the
  same rift code as pawnlib-offline, and pawnitems' gear features are
  built into realpawns. Whichever mod loads second refuses to patch and
  says so in its log.


INSTALLATION
------------

1. Install dinput8 first. Its dinput8.dll and dinput8.ini should sit
   next to DDDA.exe in your game folder.

2. Copy realpawns.dll and realpawns.ini into the same folder, next to
   DDDA.exe.

3. Open dinput8.ini in a text editor. Under the [main] section, add
   realpawns.dll to the addons line:

       addons = realpawns.dll

   If you already load other addons, separate them with semicolons:

       addons = other.dll;realpawns.dll

4. Launch the game. A realpawns.log file appears next to DDDA.exe. Near
   the top it should say:

       clones: ready
       persist: on
       pawn progression: ready
       pawn items: ready
       pawn gear: ready

   A realpawns folder is created next to the DLL. It holds one file per
   clone (named after its rift id, 12000001.xml and up) and
   next_id.txt, the next clone number. Keep it if you reinstall.
   Deleting a clone's file removes that clone: it no longer shows up in
   the rift, and its favorites entry can't be summoned.


CONFIGURATION
-------------

realpawns.ini sits next to realpawns.dll. Every switch defaults to on;
set it to 0 to turn that feature off. Cloning and the starting skills
are always on.

    [main]
    logging = truncate     ; disabled, truncate (reset each launch),
                           ; or append

    [features]
    persist = 1            ; clones' progress is saved for rehire
    pawn_progression = 1   ; Discipline, leveling, skill tabs and
                           ; vocation change for support pawns
    pawn_items = 1         ; items (and elixirs) usable from any pawn's
                           ; inventory, on that pawn; the Wakestone
                           ; (needs persist too)
    pawn_gear = 1          ; keep unequipped gear, equip restricted and
                           ; upgraded gear, Barroch's upgrade pages

Giving support pawns restricted items (with [Give] or from storage) is
on while pawn_items or pawn_gear is on: the elixirs are
restricted items.


NOTES
-----

- persist = 0: the Wakestone stays greyed out and nothing is written to
  the realpawns folder. Hired pawns still earn Discipline and level up
  while they are in your party. Clones saved earlier still show up in the
  rift as they were saved, and their files aren't updated.
- Progress is stored when the game saves. A clone that leaves your
  party before the next save, dismissed or back in the rift after dying
  (Death, drowning), is stored at that save as it was when it left:
  gear taken from it stays gone, and what it learned stays learned. The
  game takes it from its list of recently used pawns, which holds four;
  a clone you had for only a short while may not make that list, and
  then keeps its last save. Quitting without saving undoes the
  Wakestone too.
- A clone comes back from the rift fully healed, even one that was
  stored after dying.
- Right after the Wakestone, your favorites and history still point at
  the original pawn; find the clone with the level search.
- A clone of an official rift pawn is rebuilt from the game's own
  pawn data plus what it saved. Any other clone (a story or online pawn)
  is rebuilt entirely from its file: name, looks, voice and everything
  above. A copy of an online pawn carries no online information (its
  creator, its online id), so it never goes back to its creator.
- Up to 65,535 clones. Numbers are never reused, even after a clone's
  file is deleted.
- Without realpawns the game can't build a clone, so clones in your
  favorites or history simply don't show up. A clone in your party stays
  as it is: the save holds all of it.
- Upgrading from realpawns 1.2 or older: the old files in the
  realpawns folder (named 10xxxxxx.xml / 2xxxxxxx.xml) are no longer
  used and can be deleted. A rift pawn already in your party stays a
  rift pawn until you give it a Wakestone.
- Upgrading from realpawns 1.4 or older: hiring no longer makes a clone.
  Clones you already have stay clones and are still saved.
- Vocation change: the pawn tab lists the pawns that are present (not
  dead or away): the main pawn first, then the support pawns, slot 2
  before slot 3. The tab shows the name of the pawn you are on, and its
  arrow goes dark at the last one. You can pick a new vocation for each
  of them before leaving the screen; all changes are made when you
  leave. Cancelling costs nothing. Rift pawns come with every vocation
  unlocked, so they pay no Discipline to unlock one.
- Inclination: support pawns' inclinations still never drift on their
  own; only elixirs change them.
- Pawn items: a pawn that is down, dead or away can't be given an item
  this way. Using a readied arrow again unreadies it, as for you. The
  pawn's own AI may still pick other arrows by itself.
- Gear: a few specific items are blocked for support pawns by the
  game's vocation check rather than the rules above, and stay blocked.
  dinput8's ignoreEquipVocation option lifts them along with every
  other vocation restriction.
- Upgrading from pawnitems: remove pawnitems.dll from the addons line.
  Its settings are now the pawn_gear switch in realpawns.ini.


BUILDING
--------

The mod is plain C, built with the MinGW-w64 32-bit cross compiler and
its static zlib. On Debian / Ubuntu:

    sudo apt-get install gcc-mingw-w64-i686-win32 libz-mingw-w64-dev

Then, from the repository root:

    make                   build realpawns.dll
    make deploy            build and copy it to DDDA_DIR (see Makefile)
    make deploy-ini        copy the default realpawns.ini to DDDA_DIR

Edit DDDA_DIR at the top of the Makefile to point at your game folder.
deploy-ini is separate so a customised ini isn't overwritten on every
build.

Source layout:

    src/realpawns.c   DllMain, ini parsing, logging
    src/patch.c       signature-checked code patching helpers
    src/savehook.c    save-write hook (captures hired pawns)
    src/pawnxml.c     reads a pawn's progress from the save data
    src/store.c       the realpawns\ folder: one file per clone
    src/rift.c        clones rebuilt in rift lists
    src/discipline.c  Discipline and XP for support pawns
    src/skilltabs.c   support pawn tabs on the inn skill screen
    src/innate.c      vocation starting skills
    src/vocation.c    vocation change for support pawns
    src/inclination.c inclination elixirs act on the pawn carrying them
    src/pawnuse.c     Use for items in any pawn's inventory, Wakestone
    src/unequip.c     keep gear unequipped from support pawns
    src/restrict.c    equip / give / withdraw restrictions

realpawns.md has the reverse-engineering notes: every game address
used, and why.
