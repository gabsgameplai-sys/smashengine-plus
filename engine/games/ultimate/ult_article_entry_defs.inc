// ult_article_entry_defs.inc — the entrance weapons the match start makes in live play (PB-X-ENTRY3, claim ult.entry.props). Included by ult_article.c.
// Each row is a model-only article of the Blue Falcon's kind (cbf_kind): it stands at the fighter's place and facing, plays its entry_l / entry_r at the
// entrance's frames and goes with the entrance. The kinds are the game's WEAPON_KIND_* with the 0x10000 bit (the probe's item kinds share one list with the
// items', claim ult.article.kind-collision; the trace writes kind & 0xFFFF). The article ids are negative: no lua generate_article ever names them, so the
// trace harness (whose probes record these as cosmetic items, id >= 1000) is unchanged; ult_article_entry_props makes them from GameModule.entry only.
static const UltWeaponDef kWeaponsEntry[] = {
    { 0x1001A, "mario", -100, "mario_dokan", "mario_dokan", 0, NULL, 0.0F },
    { 0x10054, "luigi", -101, "luigi_dokan", "luigi_dokan", 0, NULL, 0.0F },
    { 0x1001C, "donkey", -102, "donkey_dkbarrel", "donkey_dkbarrel", 0, NULL, 0.0F },
    { 0x1002C, "samus", -103, "samus_transportation", "samus_transportation", 0, NULL, 0.0F },
    { 0x10042, "kirby", -104, "kirby_warpstar", "kirby_warpstar", 0, NULL, 0.0F },
    { 0x10051, "pikachu", -105, "pikachu_monsterball", "pikachu_monsterball", 0, NULL, 0.0F },
    { 0x100E1, "pichu", -106, "pichu_monsterball", "pichu_monsterball", 0, NULL, 0.0F },
    { 0x100D6, "purin", -107, "purin_monsterball", "purin_monsterball", 0, NULL, 0.0F },
    { 0x101BC, "gaogaen", -108, "gaogaen_monsterball", "gaogaen_monsterball", 0, NULL, 0.0F },
    { 0x1005C, "fox", -109, "fox_arwing", "fox_arwing", 0, NULL, 0.0F },
    { 0x10087, "falco", -110, "falco_arwing", "falco_arwing", 0, NULL, 0.0F },
    { 0x10067, "peach", -111, "peach_kassar", "peach_kassar", 0, NULL, 0.0F },
    { 0x1006A, "daisy", -112, "daisy_kassar", "daisy_kassar", 0, NULL, 0.0F },
    { 0x1008D, "metaknight", -113, "metaknight_mantle", "metaknight_mantle", 0, NULL, 0.0F },
    { 0x10099, "szerosuit", -114, "szerosuit_gunship", "szerosuit_gunship", 0, NULL, 0.0F },
    { 0x1009E, "pikmin", -115, "pikmin_dolfin", "pikmin_dolfin", 0, NULL, 0.0F },
    { 0x100AE, "dedede", -116, "dedede_shrine", "dedede_shrine", 0, NULL, 0.0F },
    { 0x100E3, "lucina", -117, "lucina_mask", "lucina_mask", 0, NULL, 0.0F },
    // (no row for Rosalina: her Luma is a companion body that plays its own entry_l / entry_r, ult_tico.c; a model-only Luma here drew a second one, claim ult.entry.props-gate-luma)
    { 0x100EE, "wiifit", -119, "wiifit_balanceboard", "wiifit_balanceboard", 0, NULL, 0.0F },
    { 0x100EF, "wiifit", -120, "wiifit_wiibo", "wiifit_wiibo", 0, NULL, 0.0F },
    { 0x100F5, "littlemac", -121, "littlemac_throwsweat", "littlemac_throwsweat", 0, NULL, 0.0F },
    { 0x1016B, "roy", -122, "roy_sword", "roy_sword", 0, NULL, 0.0F },
    { 0x101B6, "chrom", -123, "chrom_sword", "chrom_sword", 0, NULL, 0.0F },
    // ENTRY1228 (the playtest of 2026-12-28, Eden's frames of each match start): the props whose generate the sim's entrance asks for without a weapon of that id
    // (Isabelle's office, id 8; Greninja's Poke Ball, id 2; Pac-Man's big self, id 3) or never (Steve's stone blocks: his specializer's C++, not read). Claim ult.entry.props-b
    { 0x101D9, "shizue", -124, "shizue_office", "shizue_office", 0, NULL, 0.0F },
    { 0x1023F, "pickel", -125, "pickel_entryobject", "pickel_entryobject", 0, NULL, 0.0F },
    { 0x1013B, "gekkouga", -126, "gekkouga_monsterball", "gekkouga_monsterball", 0, NULL, 0.0F },
    { 0x10142, "pacman", -127, "pacman_bigpacman", "pacman_bigpacman", 0, NULL, 0.0F },
    { 0x100DB, "mariod", -128, "mariod_capsuleblock", "mariod_capsuleblock", 0, NULL, 0.0F },   // (the pill stack he stands in; one motion, "entry")
    { 0x10117, "palutena", -129, "palutena_gate", "palutena_gate", 0, NULL, 0.0F },   // (the temple doors she walks out of)
};
