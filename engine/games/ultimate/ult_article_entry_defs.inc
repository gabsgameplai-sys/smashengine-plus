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
    { 0x100E6, "rosetta", -118, "rosetta_tico", "rosetta_tico", 0, NULL, 0.0F },
    { 0x100EE, "wiifit", -119, "wiifit_balanceboard", "wiifit_balanceboard", 0, NULL, 0.0F },
    { 0x100EF, "wiifit", -120, "wiifit_wiibo", "wiifit_wiibo", 0, NULL, 0.0F },
    { 0x100F5, "littlemac", -121, "littlemac_throwsweat", "littlemac_throwsweat", 0, NULL, 0.0F },
    { 0x1016B, "roy", -122, "roy_sword", "roy_sword", 0, NULL, 0.0F },
    { 0x101B6, "chrom", -123, "chrom_sword", "chrom_sword", 0, NULL, 0.0F },
};
