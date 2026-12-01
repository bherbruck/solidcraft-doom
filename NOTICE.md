# Notices

## Doom engine (GPL-2.0)

`doomgeneric/` is the Doom engine as packaged by doomgeneric
(https://github.com/ozkl/doomgeneric, commit e257a09527062bfb986b6e5e0780839b6cbd5b71), which is
built on Chocolate Doom and on id Software's Doom source release.

- Copyright (C) 1993-1996 id Software, Inc.
- Copyright (C) 2005-2014 Simon Howard and the Chocolate Doom authors
- doomgeneric by ozkl and contributors

Released under the GNU General Public License, version 2 or (at your option) any later version.
The full licence text is in `COPYING`.

### Our changes

Made by Tangency Labs in 2026, under the same licence:

- `src/`: the SolidCraft screen backend (`doom_screen.c`), in-memory files for the WADs, config
  and savegames (`wasi_stubs.c`, `w_file_mem.c`) and the embedded Freedoom data.
- `doomgeneric/w_file.c`: WADs held in memory are opened in place.
- `doomgeneric/i_system.c`: no desktop error dialog; the zone is 32 MiB instead of 6 MiB.
- `doomgeneric/m_menu.c`: Quit Game explains that Escape gives the keys back to SolidCraft,
  instead of ending the program.
- The platform backends for other systems (`doomgeneric_*.c`) are left out.

Every change to the vendored files is guarded by `DOOM_CANVAS`, so `git diff` against the
vendoring commit shows all of them.

## Freedoom (BSD-3-Clause)

The plugin bundles `freedoom1.wad` from Freedoom 0.13.0 (https://freedoom.github.io/), the
Freedoom Phase 1 IWAD. Copyright (C) 2001-2024 Contributors to the Freedoom project. Its licence
is in `freedoom/COPYING.txt` (in the package: `licenses/freedoom-COPYING.txt`) and its authors are
listed in `freedoom/CREDITS.txt` (`licenses/freedoom-CREDITS.txt`).

No id Software game data ships with this plugin.

## miniz (MIT)

`third_party/miniz/` is miniz 3.0.2 (https://github.com/richgel999/miniz), used to unpack the
bundled WAD. Copyright 2013-2014 RAD Game Tools and Valve Software; copyright 2010-2014 Rich
Geldreich and Tenacious Software LLC. Licence in `third_party/miniz/LICENSE`
(`licenses/miniz-LICENSE.txt` in the package).
