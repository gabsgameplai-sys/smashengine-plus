# data/ultimate_labels/

Community name lists the Ultimate importer reads (names and constant values only; no game data). The game library
copies them into the import cache's `ultimate/labels/` when Ultimate is prepared (engine/frontend/ultprep.c); the app
never downloads them. The other bundled list, `ParamLabels.csv`, sits in `data/` itself (`data/ParamLabels.LICENSE`).

## lua_const.rs

`src/lua_const.rs` of ultimate-research/skyline-smash (https://github.com/ultimate-research/skyline-smash), at
commit d2ca90d9ecffdf9bf58efe6bcf4dd49f62ea1435 (git blob a4c8ec1479e8f353a467612bba1f732822da78dc), unchanged. It gives
the lua constants' names and values (`ult_lua.c`, `ult_match.c`, `ultimatetool`) and the names `ultx consts` gives lua2cpp's
constant table (below).

License: MIT. The project declares it in its `Cargo.toml` (`license = "MIT"`, `authors = ["jam1garner"]`) and has no
license file of its own, so the MIT text follows here with the copyright line its authors' field gives.

```
MIT License

Copyright (c) jam1garner and the skyline-smash contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## const_value_table.csv: made, not shipped

lua2cpp's constant table (`const_value_table__`, the names of its entries by index) is made locally by
`ultx consts <data.arc> lua_const.rs <out>`: the table's keys come from the game's own `lua2cpp_common.nro`, and each
key is named by the lua_const.rs name whose hash it is (xxHash64 with seed 0xFFFFFFFFFFFFFFFF, the game's
`lua_bind_hash`, as ultimate-research/lua-bind-hash-rs computes it; claim `ult.acmd.const-key-hash` in
research/ultimate/claims.toml). A key whose name lua_const.rs lacks stays unnamed; the move scripts write it `c#<index>`.
None of those has a value in lua_const.rs, so the engine never reads a value for them.

## Hashes

`Hashes` of ultimate-research/archive-hashes (https://github.com/ultimate-research/archive-hashes, commit
4c2f6336f20284f0d9834ca158c381619ee83b4a; git blob e01fcbbfa3ee957f7964b5566449b2043d4bffc9), unchanged. It names the
archive's files and directories (names only, no game data): the asset catalogue and `ultx acmd` read it from the labels
directory, where the import copies it from here.

Credit: the ultimate-research community and the archive-hashes contributors, who collected these names. The
repository states no license; it ships here with this attribution, and is replaced or removed at its authors'
request.

## ssbh_shaders.json: optional

ScanMountGoat/ssbh_wgpu's `shaders.json` (MIT) can override the renderer's discard / premultiplied-alpha flags
(ult_model.h). It is not bundled: the flags come from the shader program's id, and `ult_model.c` reads
`<labels>/ssbh_shaders.json` only when a developer puts one there.

## Refreshing

`tools/ultimate_fetch_labels.sh` (a developer tool, not part of the app) fetches the upstream lists into a folder of
your choice and compares them with these copies; copy a newer one here by hand, update its line above, and check
the Ultimate suite.
