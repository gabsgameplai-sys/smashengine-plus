# Fighter texture labels

What a fighter's textures are made of (skin, body, hair, eyes, clothing, ...), so a UI theme's `[[costume]]`
rules can recolour fighters (FRONTEND §3.18, `engine/render/skinlabel.h`, `engine/render/skinbuild.h`), in every game:
Ultimate, Smash 4, Brawl, Melee and SSB64. The labels themselves are derived from your game files on import and kept
in the import cache (`<cache>/<game>/skins`); only the files described here are in the repo.

Games are folders: `ultimate`, `sm4sh`, `brawl`, `melee`, `ssb64`. What a "texture" name is in each (the keys the
overrides and the studio use):
- Ultimate: the texture file's stem (`def_mario_001_col`); Brawl: the TEX0 name (`FitMario_BodyA`); Smash 4:
  `nut_<id>` with the costume byte cleared (`nut_4011000d`); Melee: `d<NNN>` after the first DObj drawing it
  (`e<K>f<F>` an eye frame); SSB64: `j<joint>[m<part>][t<tex>][x<n>]` after the first part drawing it.
- A *flat source*, `@...` (`@d012`, `@j12d2`, `@matGlow`): draws coloured by a material constant (SSB64's primitive
  colour, a GameCube TEV colour) or their vertex colours instead of a texture: one region, a map of one texel, so
  `[[texture]] name = "@j12d2"` or `[[region]] texture = "@j12d2" island = 1` labels it.
- Colour layers: a material's second colour texture (Ultimate's Texture1, an eye's iris over its white; Smash 4's
  second diffuse layer) and Ultimate's emission layers are textures of their own; an eye texture's name letter says
  its layer (`_w_` the white, `_b_` iris and pupil, `_g_` the gloss: `eye.gloss`).

## labels.toml: the taxonomy

One `[group.part]` table per label (`skin.skin`, `body.fur`, `clothing.top`, `eye.iris`, `mark.logo`, ...).
`keywords` are whole words of mesh, material or texture names that say a draw is that part (the earliest label
in the file wins); `identity = true` marks what every rule but a `force` one leaves alone (eyes, logos).
`[classes]` names the words that tell a texture's kind (`skin_`, `alp_`, `metal_`, `def_`, `body_`). Changing
this file changes every fighter's labels (the cache keys by it).

## species.toml: what has skin

`[<game>] <fighter> = "<species> [+skin] [body.<part>]"`, the fighter as the game's labeller keys it (Ultimate's and
Smash 4's folder names, Brawl's and Melee's cache names, SSB64's kind names: `donkey`, `koopa`, `pokelizardon`). Species: `human` (the default), `humanoid`,
`creature`, `robot`, `object`. Only used so that a rule's `"skin"` also takes the body of a creature without bare
skin (Charizard, Kirby, Yoshi); `+skin` says a creature has some beside its body (Donkey Kong's face and
chest), and `body.<part>` which label its body colour is (`body.fur`, `body.scales`, `body.feathers`,
`body.shell`, `body.hide`; `body.main` when not said).

## <game>/<fighter>.toml: manual overrides

Sparse corrections applied over the automatic labels, keyed as `ultmodeltool --labels FIGHTER --cells --png DIR`
shows them (each texture's islands, and the colour clusters within them). The app's skin studio
(`smashengine --skin-studio`, FRONTEND §3.18) paints and writes them: one entry per key, ordered texture,
material, mesh, region (so a narrower entry wins), the leading comment and the comments above entries kept.

```toml
version = 1
species = "creature +skin body.fur"   # optional: replaces the species table's entry
# skin = true                         # or only these two
# body = "body.fur"

[[region]]                            # one UV island of a texture (all its clusters, or one)
texture = "def_mario_001_col"         # the texture file's name, without the folder and .nutexb
island = 12
cluster = 1                           # optional
label = "clothing.headwear"

[[texture]]                           # every region of a texture
name = "def_partner_001_col"
label = "body.feathers"

[[mesh]]                              # the regions a mesh object's triangles cover most
name = "Mario_Hathead_VIS_O_OBJShape"
label = "clothing.headwear"

[[material]]                          # the regions a material's draws cover most
name = "skin_mario_001"
label = "skin.skin"
```

The last matching entry wins. Island and cluster numbers are stable while the game's files, the taxonomy and
the labeller's version stay the same.

## <game>/review.toml: the studio's review progress

`fighter = "ok"` (the auto labels looked right) or `"fix"` (they need overrides), one line per fighter reviewed.
