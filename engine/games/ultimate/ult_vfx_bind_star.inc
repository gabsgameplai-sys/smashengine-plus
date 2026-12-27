// Ultimate effects, round 33d: effects derived from the sim's history. Included by ult_vfx.c after emit_fx; presentation only.

// claim ult.vfx.bind-star: the star of Mewtwo's Disable ball (see ult_vfx_stun.h).
static void vstun_derive(UltVfx *u, UvEmit emit, void *ectx, u64 tick, u32 *seq)
{
    if (!u->vstun_bind.used || tick < u->vstun_bind.tick) return;
    UvEmitter em = { emit, ectx, tick, u->vstun_bind.ent, seq, -1 };
    emit_fx(&em, UC_EFFECT, UF_WORLD, ult_hash40("mewtwo_kanasibari"), 0, u->vstun_bind.pos[0], u->vstun_bind.pos[1], u->vstun_bind.pos[2], 1.0F);
    u->vstun_bind.used = false;
}
