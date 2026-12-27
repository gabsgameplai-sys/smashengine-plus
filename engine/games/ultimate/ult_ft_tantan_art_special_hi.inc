// ult_ft_tantan_art_special_hi.inc — Min Min's up special arms (research/ultimate/status_interpreter.md section 68e). Included by ult_article.c after ult_ft_tantan_art_grab.inc.
//
// The up special on the ground (SPECIAL_HI_GROUND_JUMP 501, frame 3) lists four articles (sp_tantan_w50a_usp_g 431 .. 445): the left rope, the left fist, the right rope and the right fist (ids 0 .. 3,
// the lifted lua generates the two ropes and the ropes make their fists, as in the attack statuses), all in state 0 with no box. The ropes stand where the fighter was when they were made and
// play their motion at one frame a record from 0; the fists stand beside the fighter (the left one 2.63 ahead, the right one 3.04 behind, 6.5 up) and rise with the jump from the sixth record on,
// their own motion running to frame 10 and waiting there. The status's end removes the ropes (the lifted lua: Article.remove_exist), and the fists go with them.
// In the air (SPECIAL_HI_AIR_REACH 504, frame 0, sp_tantan_w50a_usp_air 452 .. 471) only the left arm is made; its rope sits on the fighter (state 11 for 11 records, then 0) and the fist flies up
// and comes back; both motions start again from 0 at the record the reach motion ends (11 records after the make). Claim ult.w52e.up-arms.
// The places are the recordings' (a per-record table, claim ult.w52e.up-places): the game runs a spring chain for them.
static const f32 kTmUpG[3][2][15] = {   // [left, right with the Megawatt fist (punch2; the Ram Ram's is not recorded: it takes this row), right with the Dragon's (punch3)][forward from the made place, height above it][record since the make]
    { { 2.626F, 2.641F, 2.625F, 2.603F, 2.607F, 2.660F, 2.618F, 2.584F, 2.595F, 2.613F, 2.614F, 2.634F, 2.665F, 2.714F, 2.750F },
      { 6.502F, 6.451F, 6.438F, 6.432F, 6.426F, 6.430F, 6.515F, 6.810F, 7.414F, 8.811F, 11.268F, 14.480F, 18.453F, 23.068F, 27.827F } },
    { { -3.040F, -3.028F, -3.047F, -3.048F, -3.046F, -3.039F, -3.037F, -3.064F, -3.113F, -3.427F, -3.924F, -4.318F, -4.668F, -4.935F, -5.137F },
      { 6.494F, 6.450F, 6.439F, 6.434F, 6.433F, 6.428F, 6.459F, 6.657F, 7.230F, 8.411F, 10.269F, 12.744F, 15.902F, 19.563F, 23.356F } },
    { { -3.040F, -3.026F, -3.050F, -3.047F, -3.047F, -3.036F, -3.042F, -3.071F, -3.120F, -3.422F, -3.915F, -4.317F, -4.668F, -4.936F, -5.137F },
      { 4.745F, 4.702F, 4.690F, 4.687F, 4.683F, 4.680F, 4.894F, 5.514F, 6.563F, 8.114F, 10.195F, 12.746F, 15.902F, 19.563F, 23.356F } },
};
static const f32 kTmUpA[2][20] = {   // the air reach's left fist: forward, height (from the fighter's place of the make)
    { 3.554F, 5.241F, 6.850F, 8.465F, 10.076F, 11.693F, 12.695F, 13.235F, 13.449F, 13.293F, 12.888F, 12.182F, 11.484F, 10.786F, 10.112F, 9.422F, 8.727F, 8.006F, 7.341F, 6.629F },
    { 20.602F, 27.017F, 33.698F, 40.266F, 46.725F, 53.069F, 57.289F, 58.870F, 58.690F, 57.314F, 54.616F, 50.527F, 46.093F, 41.548F, 36.890F, 32.124F, 27.296F, 22.479F, 17.647F, 12.826F },
};
#define TM_UP_AIR_REACH 11   // records of the air reach's first motion (the rope's state 11)
#define TM_UP_AIR(a) ((a)->pkw[2])   // 1: made by the air reach (504)

static void tm_up_made(World *w, Entity *owner, Entity *rope, Entity *fist)
{
    const bool air = ult_cext(owner)->status >= 503;
    UltArticle *ra = ult_art(rope);
    TM_REGIME(ra) = TM_UP;
    TM_UP_AIR(ra) = air;
    ra->pkf[5] = owner->posture.pos.x;
    ra->pkf[6] = owner->posture.pos.y;
    ra->frame = 0.0F;
    ra->rate = 1.0F;
    set_status(w, rope, air ? 11 : 0);
    if (fist) {
        UltArticle *fa = ult_art(fist);
        TM_REGIME(fa) = TM_UP;
        TM_UP_AIR(fa) = air;
        fa->pkf[5] = ra->pkf[5];
        fa->pkf[6] = ra->pkf[6];
        fa->frame = 0.0F;
        fa->rate = 1.0F;
        if (air) tm_play(w, fist, ult_hash40("special_air_hi"), 0x178604e2caULL);   // (the reach's fist carries a capsule of 9 damage; the ground's has no box)
        tm_up_move(w, fist);
    }
    tm_up_move(w, rope);
}

// the rope's own place: where it was made on the ground, on the fighter in the air; the fist's: the table of the record
static void tm_up_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    if (a->born != w->tick) e->situation = SM_AIR;   // (listed on the ground in the record of the generate)
    if (tms_kind(e->art.kind)) {
        e->posture.pos = TM_UP_AIR(a) ? v3(own->posture.pos.x, own->posture.pos.y, 0.0F) : v3(a->pkf[5], a->pkf[6], 0.0F);
        return;
    }
    const Entity *rope = tm_find_c(w, e);
    s32 k = (s32)w->tick - (s32)a->born;
    f32 lr = (f32)e->posture.facing, fx, fy;
    if (TM_UP_AIR(a)) {
        s32 n = k < 20 ? k : 19;
        fx = kTmUpA[0][n];
        fy = kTmUpA[1][n];
    } else {
        s32 n = k < 15 ? k : 14, side = rope && rope->art.kind == ULT_WK_TANTAN_SPIRALRIGHT ? (e->art.kind == ULT_WK_TANTAN_PUNCH3 ? 2 : 1) : 0;
        fx = kTmUpG[side][0][n];
        fy = kTmUpG[side][1][n];
    }
    e->posture.pos = v3(a->pkf[5] + lr * fx, a->pkf[6] + fy, 0.0F);
}

// one record of the arms: the motion frames count a record each (the air reach's restart at its 11th), and the pair goes with the status (the fighter's end code removes the ropes)
static void tm_up_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) return;
    const Entity *own = world_entity(w, e->art.spawner);
    if (tmp_kind(e->art.kind)) {
        if (!tm_find_c(w, e)) { remove_weapon(w, e); return; }
    } else if (!own || own->kind != SM_KIND_FIGHTER || ult_cext(own)->status < 500 || ult_cext(own)->status > 505) {
        Entity *f = tm_find(w, e, false);
        if (f) remove_weapon(w, f);
        remove_weapon(w, e);
        return;
    }
    s32 k = (s32)w->tick - (s32)a->born;
    const bool restart = TM_UP_AIR(a) && k >= TM_UP_AIR_REACH;
    const f32 was = a->frame;
    a->frame = (f32)(restart ? k - TM_UP_AIR_REACH : k);
    if (tmp_kind(e->art.kind) && TM_UP_AIR(a) && !restart) script_step(w, e, &e->scripts[0], 1.0F, was);
    if (tms_kind(e->art.kind)) {
        s32 st = TM_UP_AIR(a) && !restart ? 11 : 0;
        if (a->status != st) set_status(w, e, st);
    }
}

// the air fist's capsule (sp_tantan_w50a_usp_air 452 .. 460): about 0.5 ahead of and 2.97 above the fist, the offset turning with the fist's tilt (a table of the nine records it lives)
static bool tm_up_place_hb(World *w, Entity *e, Hitbox *hb)
{
    static const f32 kFwd[9] = { 0.512F, 0.514F, 0.518F, 0.533F, 0.558F, 0.598F, 0.660F, 0.750F, 0.880F };
    static const f32 kUp[9] = { 2.971F, 2.971F, 2.970F, 2.967F, 2.963F, 2.955F, 2.942F, 2.920F, 2.884F };
    static const f32 kZ[9] = { -0.0016F, -0.0045F, 0.0036F, 0.0139F, -0.0049F, -0.0019F, -0.0161F, 0.0294F, -0.0088F };   // (the spring chain's depth jitter, as recorded)
    s32 k = (s32)w->tick - (s32)ult_art(e)->born;
    k = k < 0 ? 0 : k > 8 ? 8 : k;
    Vec3 q = v3(e->posture.pos.x + (f32)e->posture.facing * kFwd[k], e->posture.pos.y + kUp[k], kZ[k]);
    if (hb->state == SM_HB_NEW) { hb->pos = hb->pos_prev = q; hb->state = SM_HB_FIRST; }
    else { hb->pos_prev = hb->pos; hb->pos = q; hb->state = SM_HB_SWEPT; }
    return true;
}

// the rope of an up special goes (the status's end code): its fist goes with it
static void tm_up_gone(World *w, const Entity *rope)
{
    if (!tms_kind(rope->art.kind) || TM_REGIME(ult_cart(rope)) != TM_UP) return;
    Entity *f = tm_find(w, rope, false);
    if (f) ult_art(f)->ended = 1;
}
