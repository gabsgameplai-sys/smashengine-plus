// ult_ft_ness_art_pkfire.inc — Ness's PK Fire spark's hit test, Mario's F.L.U.D.D. water, Yoshi's egg (research/ultimate/status_interpreter.md section 43b). Included by ult_article.c
// after ult_ft_pikachu_art.inc.

// PK Fire's spark hits one record after the geometry (sp_ness_pkfire_hit 347 / 348: the sphere overlaps Fox at 347, the game's hit is in 348): the hit test sees the hitbox as the record before
// showed it, as the Hydro Pump's water does (gwat_lookback); the trace shows the present place. Claim ult.ness.fire-lookback.
static void nfire_lookback(Entity *e)
{
    UltArticle *a = ult_art(e);
    Hitbox *hb = &e->hit.hb[0];
    if (hb->state == SM_HB_OFF) { a->wpn_b[0] = 0; return; }
    Vec3 cur = hb->pos, curp = hb->pos_prev;
    if (a->wpn_b[0] && hb->state != SM_HB_FIRST) {
        hb->pos = v3(a->wpn_f[0], a->wpn_f[1], a->wpn_f[2]);
        hb->pos_prev = v3(a->wpn_f[3], a->wpn_f[4], a->wpn_f[5]);
        a->bl_save[0][0] = cur, a->bl_save[0][1] = curp;
        a->bl_back |= 1u;
    } else {
        a->bl_back &= (u8)~1u;
    }
    a->wpn_f[0] = cur.x, a->wpn_f[1] = cur.y, a->wpn_f[2] = cur.z;
    a->wpn_f[3] = curp.x, a->wpn_f[4] = curp.y, a->wpn_f[5] = curp.z;
    a->wpn_b[0] = 1;
}
