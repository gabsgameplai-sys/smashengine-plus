# Controller line art

`tools/art/gen_controller_art.py` draws the three device icons (GameCube, generic pad, keyboard) and writes them to
`engine/frontend/app/ctrl_art.h`. Nothing here is traced from outside art.

`src/` holds two Wikimedia Commons SVGs the icons were originally flattened from; the generator no longer reads them:
- `src/gc_controller.svg`: "Nintendo GameCube Controller SVG.svg", CC BY-SA 4.0
- `src/switch_joycon.svg`: "Nintendo Switch Joy-Con illustration.svg", public domain
