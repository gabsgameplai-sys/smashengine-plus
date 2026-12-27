# The wide rule (WEEB TRASH)

A visual gag that is also a gameplay rule: every fighter's skeleton is stretched along both horizontal axes (the stage's x and
its depth z, never the vertical y), so fighters are fatter and their moves reach further and wider, while the head keeps
its proportions. A deliberate mod rule: there is no original to match (DESIGN §2.1), and rule off is the games' own behaviour
byte for byte.

## The rule

`MatchRules.wide` (sm_world.h): the factor in hundredths, 0 = off, valid 101..250 (140 = 1.4x). It is part of the synced
match description (`MatchDesc.wide`, from the room's theme: theme.toml `wide = 1.4`), copied into the World at the match
start and kept by `sim_rules_enable`. f32 only, no libm; `sm_wide.h` holds the shared pieces.

## Axes

Both horizontal axes: the stage's x and its depth z, about the fighter's own origin (its posture position), never the
vertical y (height, ECB height and jumps stay). The same factor on x and z makes the map a uniform scale in the horizontal
plane, so it commutes with a rotation about y: a fighter turned by its facing, a turntable on the select screen or a spin all
stay the same shape, with no per-game bone-axis table. Reach grows in front, behind and towards the camera.

## Stretch and the neck

The stretch is a world-space affine map applied to the fighter's joint world matrices once the game has built them and before
anything reads them:

- body joint: x' = ox + k (x - ox), z' = oz + k (z - oz), and the same on every basis row (the joint's frame is stretched);
- neck joint and everything below it in the tree (the head's joints): the matrix keeps its shape and its origin moves to where
  the neck's origin went: shift = (k - 1) * (neck.xz - o.xz). That is the inverse scale from the neck joint up, so the head is
  attached and unstretched in both axes.

Hurtboxes, hitbox positions, the shield and bone-following drawing all read those matrices, so they agree by construction.

The neck is found from the skeleton's shape once per character at load (`sm_wide_find_neck`): the highest joint at the rest
pose is the head's tip; along the path from the root to it, the last joint with two or more other branches is the chest
(the shoulders' fork), and the next joint on the path is the neck; a body without such a fork takes the chain's top quarter.
Melee's joints have no names, but each fighter's parts table (PlCo.dat) says which joint is `FtPart_NeckN`, and that is its neck
(`mskel_find_neck`). The plain shape rule had stopped inside the head for 21 of Melee's 33 kinds (a head hangs a ring of single joints:
eyes, mouth, hair, so the head's own joint looked like the last fork) and carried only one leaf joint, so those heads were stretched
(fixed 2026-12-20, WEEB-FIX3). Without a NeckN (Kirby, Jigglypuff, Yoshi, Ganondorf, the hands) Melee uses the shape rule counting only
limbs, branches at least three joints deep (`sm_wide_find_neck_limbs`): Kirby's and Jigglypuff's whole body ball, Yoshi's neck joint,
Ganondorf's neck; it agrees with NeckN on every fighter that has one but Bowser (one joint lower). `melee_wide --necks` prints the table.
Brawl, Smash 4 and Ultimate name their joints, so they take the named neck first (Brawl `NeckN`, else `HeadN`, else `BodyBN`;
Smash 4 `NeckN`; Ultimate "Neck") and keep the shape rule only as the fallback (see "Per game").

## Shapes

Elongated, on both horizontal axes, not just moved out:

- **Hurtboxes** are tested through their joint's inverse matrix (SSB64: oriented boxes; Melee: capsules whose radius is measured in the
  joint's space, `lbColl_80006E58`), so a stretched joint matrix elongates them exactly: a box or capsule 1.4x longer along x and z in the
  world, as the bones. Head hurtboxes keep their shape (the neck's subtree is only translated). Brawl, Smash 4 and Ultimate test hurtboxes as
  capsules / spheres between world ends with a radius, so there the ends are stretched with the bones and the radius is approximated as
  for hitboxes.
- **Hitboxes** are spheres (a swept sphere is a capsule along its travel). A sphere cannot be elongated by a bone matrix, so it is
  approximated by scaled offsets and a bigger sphere: the centre is placed through the stretched joint (the offset stretches with the bone), and
  the tested radius is scaled by the mean of the three axis factors, (2k + 1) / 3 (`sm_wide_radius`): the reach along the facing axis grows with the bone offset
  and the sphere, a little less than the full factor on the sphere alone, which keeps y thicker than the rule-off hit but not as tall as the horizontal
  reach. The stored radius is never changed (it would compound); each game's test function reads the scaled radius.
- **The shield** follows its joint matrix (its radius is measured in it), so it grows with the body.
- **Environment collision (ECB, ledge boxes, platforms)** is not touched: fighters still fit on platforms and grab ledges as
  before, only their bodies and attacks are wide (Melee and Brawl read their ECB bones from the unstretched pose directly).
- **Articles and projectiles** keep their own sizes. Where a game reads the stretched matrices (the hit places, the shield, Melee's
  joint lookups `melee_joint_mtx` / `melee_joint_point`) an article spawns at the stretched place; a few direct bone lookups
  that bypass them (SSB64's `ssb64_skel_point` for a projectile's muzzle, Melee's dynamics chains and hair) use the unstretched
  bones, so a projectile can leave a wide fighter from its unstretched hand: recorded, not fixed.

## Rendering

The in-match model is drawn from the sim's joint matrices for SSB64 (and Melee), so it is stretched with the sim. Menu
poses (CSS live fighter, baked portraits, stills) apply the same map to the pose's matrices with the same neck
(`models.c`), keyed by the theme's `wide`; the portrait bake's variant hash includes the factor (`suitdraw_variant_hash`).

The decal tee (data/suits/README.md "The decal tee", "Decal boxes") is fitted on the unstretched model and then stretched with it
(2026-12-21): its build poses the fighter with the menus' stretch off on its own thread (`*_model_wide_off_this_thread`), so the
shirt region, the placement and a decal box (drawn on the unstretched bind pose) are all in the unstretched model's units; its draw
reads the stretch off the root joint's frame (its x and z columns k times its y's), places the picture on the unstretched frame and
multiplies the projection by the stretch's inverse about the root's origin, so the picture is k times wider on a k times wider chest
in a match, the select screen and the portraits alike. Before, the picture stayed unstretched (the mask widened under a picture of
the rule-off width, placed in the stretched build).

## Per game

- **SSB64**: `ssb64_place_joints` (ssb64_hit.c) applies `ssb64_skel_wide` (ssb64_skel.c) to the joint world matrices; the neck is
  `SSB64Skel.neck`, found by `ssb64_skel_find_neck` at load; hitboxes are placed through the stretched matrices; `test_radius`.
- **Melee**: `melee_joint_mtx` and `melee_world_all` (melee_hit.c) stretch through `mskel_wide_all` (melee_skel.c); the neck is
  `MeleeChar.neck` / `MeleeFighterModel.neck` (`mskel_find_neck`: the parts table's NeckN, else the limbs' shape rule); `hit_radius`.
- **Brawl**: `brawl_skel_pose` (brawl_skel.c) applies `brawl_skel_wide` to a fighter's posed bones after the leg IK, so every reader (hurtboxes, hitboxes,
  the shield, the grab nodes, the articles' bone lookups, the drawn model) sees the stretched skeleton; `brawl_skel_pose_raw` (the ECB) and
  `brawl_skel_pose_unwide` (the ledge catch's placement) do not. The neck is `BrawlChar.neck` / `BrawlFighterModel.neck` (`brawl_skel_find_neck`): the
  joint named `NeckN`, else `HeadN`, else `BodyBN`, the shape rule as the last resort. Of the 46 fighters (`build/brawl_wide --necks`) 41 have NeckN; Squirtle takes
  HeadN (its NeckJ is a leaf), Kirby, Jigglypuff, Meta Knight and the Subspace ball take BodyBN (head and body are one piece; the face and ears hang on it). Hit
  radii: `brawl_hit_radius` (hurt, counter, shield, clank, Dedede's inhale); catch boxes: the TopN offset stretches, the box radius takes `sm_wide_radius`. Hurt
  capsules are placed through the stretched ends (both of them); a stretched bone is uneven, so only the head's bones keep the bone-space capsule test
  (`hnu_part`), the rest are tested as plain capsules with the unscaled radius. Menu poses: `brawl_clip_pose` through `brawl_model_set_wide`.
- **Smash 4**: `sm4sh_pose_world` (sm4sh_skel.c) is the raw pose (`sm4sh_pose_world_raw`) put through `sm4sh_wide_begin` / `sm4sh_wide_mats`; the neck is
  `Sm4shChar.neck` = the bone named `NeckN` (`sm4sh_skeleton_find_neck`, sm4sh_anim.c: every fighter has it; the shape rule is the fallback). Hurt capsules
  read the stretched matrices (both ends) and their tested radius is scaled except on the head's joints (`sm4sh_wide_hurt_mul`); hit and grab box centres
  are placed from the raw matrices (`hitbox_point` reads the joint axes at unit length) and the point goes through the same map (`sm4sh_wide_point`);
  tested hit radius `sm4sh_wide_hit_mul`; the shield bubble is scaled likewise. The jostle box, the ledge catch and the slope IK's ankle read the raw pose.
  Menu poses: `sm4sh_model_set_wide` (sm4sh_model.c).
- **Ultimate**: `ult_pose_world` (ult_skel.c) is the one place the joints' world matrices are made for everything (hurtboxes, hitboxes, grab and reflect boxes, the shield, the natives' joint
  reads, the effects' bones and the drawn model), so the stretch is applied at its end (`ult_wide_apply`); `ult_pose_world_raw` is the unstretched pose, which the environment (the airborne
  rhombus, the ledge catch's hip) and the places a held fighter is put at read. The neck is the joint named "Neck" (`ult_skeleton_neck`, `UltChar.neck`; all 94 fighters have one, none needed the
  shape rule, and no limb joint hangs under it); `UltChar.wide_head` is its subtree. A hitbox's centre is taken along the joint's unit axes on the raw pose and the map applied to the point
  (`ult_wide_point`: an offset stretches with the bone, a head joint's is carried), both ends of a capsule; `hb_radius` multiplies the tested radius by `sm_wide_radius`; a body hurtbox's tested
  radius is `sm_wide_radius` of its definition's (set on each placing, not compounded), the head's keeps its own. A fighter hanging from its grabber (`thrown_rot`) is not stretched.

Rendering: in a match the SSB64 and Melee models draw from the sim's matrices (the previous pose of Melee's interpolation is stretched
the same way). Menu poses (CSS live fighters, results, stills, the portrait bake) go through `ssb64_clip_pose` and `melee_demo_pose` /
`melee_clip_pose`, which apply the stretch when the frontend has set the theme's factor (`ssb64_model_set_wide`,
`melee_model_set_wide`, from `suitdraw_set_wide`); the portraits' variant hash (`suitdraw_variant_hash`) holds it.

## Tests

`ssb64_wide`, `melee_wide`, `brawl_wide` (rule on vs off in one jab: stretched joints, the neck's basis unchanged, y untouched, the hitbox and hurtboxes 1.4x out in x and z,
the ECB unchanged, determinism, a mid-jab snapshot re-stepped); the trace suites (rule off) stay byte for byte as before. A match in a room
takes the factor from the theme (`SessionTheme.wide` -> `MatchDesc.wide` -> `World.rules.wide`); the local `--wide PCT` flag and
the harness's `--wide PCT` set it by hand.

Ultimate's drawing: in a match the model is posed from `ult_pose_world`, so it is stretched with the sim; an article held on a fighter's joint (Fox's blaster) hangs on the stretched joint's place
with the unstretched joint's frame (`ult_pose_world_attach`, models.c), so it keeps its own size. Menu poses (CSS, portraits, stills) stretch `ult_fighter_demo_pose` about the origin
(`ult_model_set_wide`, from `suitdraw_set_wide`; only a fighter's own model, never an article's); `ult_fighter_demo_pose_flat` is the unstretched one for the places that read a joint's local frame
(Mewtwo's swing joints). Test: `ultimate_wide` (Mario's jab at 1.6, the neck of the whole roster). Known gaps: the natives' own derived values (the tumble's joint-direction reads, the
Pikmin's follow places) see the stretched joints; the drawn shield bubble keeps its size while its tested radius grows; an article that takes a joint's place and frame (a Pikmin's cling, a
thrown article) takes the stretched ones.
