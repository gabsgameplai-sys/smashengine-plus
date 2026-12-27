# Weapons whose first pos_prev looked like a joint (wave 53, task 53e)

Claim ult.w53e.spawn-sweep-radius; status_interpreter.md 69e.

| Weapon | Result |
|---|---|
| Kamui's Dragon Fang Shot (tap and charged) | first record equals the game (sp_kamui_art, _away, _charge, _chargehit, _air: windows removed); the full-charge shot has no point |
| Greninja's Water Shuriken | equals the game (sp_gekkouga_art, _away, _air, _airshot: windows removed); the MAX_SHOT shuriken has no point |
| Link's Remote Bomb | equals the game (sp_link_bomb, _hit, _hold, _up); the explosion box 532-533 of sp_link_bomb_up stays windowed (the game's pos_prev = pos) |
| Yoshi's egg on the ground | equals the game (sp_yoshi_art, sp_yoshi_egg_throw) |
| Bowser / Giga Bowser / Charizard breath | radius rule found (size x the breath's scale), the founder's rhombus centre is not (Bowser 8.308 against the nodes' 6.9): open |
| Pac-Man's key, the holy water of Richter / Simon | items: P is not a rhombus centre of any tick: open |
| Popo's Ice Shot, Yoshi's air egg | open |

How it was found: the weapon's GroundModule safe position (+0x70) dumped with --rdump `w<id>` in four short headless sessions (sp_kamui_charge, sp_kamui_art, sp_gekkouga_art, sp_koopa_air; the founder's GroundModule shape record too).

Windows: sp_kamui_* / sp_gekkouga_* / sp_link_bomb* pos_prev windows removed (suite.sh); the other 145 pos_prev windows of 52b's table are unchanged except those scenarios.

Proposed specials level (data/ is not edited): no change.

NETPLAY_BUILD_ID: needed.
