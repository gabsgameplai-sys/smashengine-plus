# Themed portraits: the cost of generating them (2026-12-14)

What it is: FRONTEND §3.13 "Themed portraits". A room theme with `[[props]]` (MLG, Downward Spiral) gets a variant of every baked portrait
with the props on, made by `portraitbake --theme-props DIR`, in the cache's `<game>/bakeport_v/` namespace.

## Measured (Apple silicon Mac, RelWithDebInfo, one process, GL on a hidden window)

MLG (sunglasses), every fighter at the portrait spec's costumes (0 and 1), all five games, a cold variant namespace, the plain bakes and the
suits' regions bakes already in the cache, machine otherwise quiet:

| | bakes | per bake | disk |
| --- | --- | --- | --- |
| ssb64 | 24 | 0.29 s | 16 MB |
| melee | 52 | 0.33 s | 50 MB |
| brawl | 80 | 0.40 s | 78 MB |
| sm4sh | 116 | 0.46 s | 134 MB |
| ultimate | 179 | 0.72 s | 202 MB |
| all | 451 (450 baked, 1 failed: brawl mr_game_and_watch c1, "the model failed to load", the plain bake fails the same) | 0.53 s of bake, 0.84 s wall with the model loads and the props' builds | 480 MB |

Wall time 380 s (254 s user, 21 s sys, peak 3.3 GB resident: Ultimate's models). Downward Spiral (suit + glasses), the same run through the
app's own on-demand path (`themebake.c`) on a machine at load average 20+ from other agents: 442 s, 410 MB. So about 6.5 to 7.5 minutes, 0.4 to 0.5 GB.

Every costume (`--all`, `SM_THEME_BAKE=all`): 1539 bakes, so about 3.4 times that: roughly 20 to 25 minutes and 1.4 to 1.7 GB per theme. The plain
portraits are 12 GB of bakes for the whole library (ssb64 0.4, melee 1.0, brawl 3.6, sm4sh 2.6, ultimate 4.0 GB), a themed variant is about 4% of that
for the default costumes.

Not measured: a mid-range PC. Guess from the split (the bake's GL capture is a small share, the model loads, the AO's 96 depth passes and the PNG/
deflate are CPU; the process is single-threaded apart from the suits' worker): a 4-core desktop of the 2020 class and an integrated GPU is 1.5 to 2.5
times slower per bake, so 10 to 18 minutes for the default costumes, 30 to 60 for all of them. The first themed grid is fully themed after that.

## Where it runs

A child process of the app (`themebake.c`, SDL_Process, `nice -n 10` on POSIX): its own GL context on a hidden window, never shown. Not a thread:
the bake needs its own GL context and the model imports hold the games' files, and a crash or a 3 GB peak stays out of the app. The menus never wait on
it; the cost to the app is CPU and GPU contention (the box stays interactive: the child is `nice`d, but a GPU has no nice). The app looks for
finished bakes every 3 s (`bakedart_variant_rescan`), so the grid turns themed cell by cell, in the order the tool bakes (the roster's, game by game:
ssb64 first, Ultimate last), the plain portraits shown meanwhile. A first look at the roster themed is in the first minute for SSB64 and Melee, the last
Ultimate cell after the full time. A finished run leaves `<cache>/bakeport_v/<theme>.<hash>.done` (the hash covers the props and the suit files), so a
later start asks for nothing; closing the app kills the child and the next start resumes (bakes already made are skipped).

## Recommendation

On first use of the theme, in the background, which is what is built: the menus stay usable, a player who never picks the theme pays nothing, and the
plain portraits stand in meanwhile. Pre-baking at first launch would spend 7+ minutes of CPU, 0.5 GB per theme and a 3 GB peak on a first start that
may never see the theme; lazily per visible cell would load Ultimate's models one at a time on the menus' own frames (0.8 s each: stutter). Two
refinements worth doing if the owner wants a faster first look: order the tool's jobs by what the select screen shows first (the games in the
grid's order, costume 0 before 1), and offer a "bake all themes' portraits" button in the shell beside the library import, which runs the same tool for
every theme with props (`portraitbake --theme-props DIR --done-marker` per theme, or ahead of shipping a user's content folder). `SM_THEME_BAKE=0` turns
the on-demand run off, `all` bakes every costume.

## Limits

- Costumes the run didn't bake (default 0 and 1 only) show the plain portrait; costume cycling on the themed grid falls back to plain there.
- A fighter without a suits regions bake (`--suit-sheet GAME`) has no variant; its plain portrait stays.
- SSB64 Jigglypuff's glasses sit off the face in its select pose (the anchor of a root-slot rig); the same anchor is in a match.
- The glasses follow the head joint on the select screen (carry), which a match's draw doesn't use.
- Olimar's glasses are hidden in his lying select poses (Brawl, Smash 4, Ultimate: the face is turned away).
