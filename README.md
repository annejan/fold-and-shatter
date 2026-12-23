# Fold and Shatter, on the Tanmatsu

A speed test of one part of a demo: 48 seconds, then a screen with the frames per second and the
milliseconds of each part. The same numbers go to `/sd/foldandshatter/log.txt`.

- `make install-bin`, then `make run`: put the ready-made `foldandshatter.bin` on the badge (BadgeLink).
- `make install`, then `make run`: build it first (ESP-IDF v6.0.2).
- `make -C desktop`: the same drawing code on a PC.
- `python3 tools/icon.py`: draw the icons in `metadata/` again (needs Pillow).

F1 plays it again, the volume keys work (it starts at 40), Esc goes to the launcher.

The pictures are 400x240, and 320x192 in the tube, which is the most work; the panel shows both at its
full size. On the badge the film runs at about 37 pictures a second on average (version 1.1.0).

The sound is a ready-made track in this test (`sound/take.ima`, made by the first version's code).
Columns: SETUP and TILES are the city; STEP is the sand's movement, DRAW its picture.

The code is MIT, the build files CC0-1.0; `port-kit/` has its own licences.
