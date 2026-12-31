// bumperstudio.cpp — the victory studio (studio.h "the bumper studio"; FRONTEND §3.10 "The victory screen"). A quick match plays in the
// window's top left: the game, the stage, up to four fighters, each port a CPU (at a level) or a pad. Its ending is kept by itself (main.c
// vs_record: a snapshot a second before the deciding KO and every pad from there to the results), and PLAY ENDING plays it again full window
// as a real match does: the last second, the match -> victory transition (victoryfx.h), the victory screen over the theme's background, with
// the day or night of the studio's toggle (the transition reads it; the victory screen will). Esc or BACK returns to the studio.
// "fast" (on by default): a match whose ports are all CPUs is simulated unpaced and unseen until it's decided (main.c vs_fast_match: about
// 250x real time for Melee, 60x for Ultimate), its ending kept as usual; PLAY's fast replay up to where it starts isn't drawn either.
// The choices are kept in <data>/victory/victory_studio.toml. Presentation tooling: the session is the app's local one, never a room.
// (The kill-frame samples, their stage probes and the CPU compositor the bumper studio had are gone: git history has the old file.)
extern "C" {
#include "cssview.h"
#include "fsession.h"
#include "manifest.h"
#include "audio.h"
#include "mesh.h"
#include "netplay.h"
#include "nightant.h"
#include "nightbeat.h"
#include "nightcutout.h"
#include "nightflat.h"
#include "nightmiss.h"
#include "nightpic.h"
#include "nightplaylist.h"
#include "nightpool.h"
#include "nightscene.h"
#include "nightrewind.h"
#include "nightsol.h"
#include "nightterm.h"
#include "nightsphere.h"
#include "nightshadow.h"
#include "nightvoid.h"
#include "nightvar.h"
#include "rm_png.h"
#include "stb_image.h"
#include "sm_cache.h"
#include "studio.h"
#include "ui/paperfx.h"
#include "ui/results_pool.h"
#include "ui/vtrans.h"
#include "victoryfx.h"
}

#ifdef SM_IMGUI
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "imgui.h"

namespace {

const char *const kGameLabel[MGAME_COUNT] = { "SSB64", "Melee", "Brawl", "Smash 4", "Ultimate" };
const char *const kPhase[] = { "select", "loading", "match", "victory screen", "stage select" };
constexpr int NP = 4;

struct Port {
    bool on = false;
    int cell = -1;      // a content cell of the game
    bool cpu = true;
};

// A saved ending on disk (<cache>/victory_matches): its file and header.
struct Saved {
    std::string path;
    BumperVsFileHead h;
    bool playable;      // this build wrote it
};

struct VS {
    bool open = false;
    BumperStudioEnv env;
    std::string file;
    int game = MGAME_MELEE;
    int stage = -1;     // content stage, -1 the reference one
    Port port[NP];
    int level = CSS_CPU_LEVEL_DEFAULT, stocks = 1;
    bool fast = true;   // an all-CPU match simulated unpaced and unseen until decided (BumperVsSetup.fast)
    bool night = false;
    char bg[64] = "";
    int day_kind = -1;    // the day transition's way (vtrans.h VTL_KINDS), -1 the match's random one
    int paper_anim = -1;  // the victory screen's paper entrance (paperfx.h PAPER_ANIMS), -1 the match's random one
    int from = BUMPER_FROM_LAST_SECOND;   // where PLAY starts (studio.h BUMPER_FROM_*)
    bool narrator = false;     // the night screen's narrator (Fred's lines; off by default since 2026-12-22, audio.h)
    bool one_scene = false;    // the night screen: the deciding KO alone, held (else the scenes in turn)
    u64 frame = 0;
    char status[256] = "";
    std::vector<Saved> saved;
    char night_path[600] = "";   // the Night section's "add a file" path
    int night_del[NIGHT_KINDS] = { -1, -1 };   // the row whose delete waits for its second click
    struct Thumb { std::string name; MeshImage *img = nullptr; int w = 0, h = 0; };
    std::vector<Thumb> thumbs;   // the images' previews (by file name)
    int del_armed = -1;   // the saved row whose delete waits for its second click
    // dev: $SM_VS_AUTO=N (a screenshot run): start a CPU match, play its ending once kept, and stay busy until N frames into its victory screen
    int auto_frames = 0, auto_res = 0;
    bool auto_started = false, auto_played = false;
};
VS S;

// How PLAY behaves: the overrides the transition and the victory screen read (presentation only; cleared when the studio closes).
void apply_play()
{
    victoryfx_force_kind(S.day_kind);
    paper_anim_force(S.paper_anim);
    app_audio_night_narration(S.narrator);
    results_night_single(S.one_scene);
    if (S.env.match.set_from) S.env.match.set_from(S.env.match.user, S.from);
}

const SessionContent *content() { return S.env.content; }

std::vector<int> game_cells(int g)
{
    std::vector<int> v;
    const SessionContent *c = content();
    if (!c) return v;
    for (int i = 0; i < c->ncells; i++) {
        const int e = session_cell_entry(c, i, g);
        if (e >= 0 && e < c->nroster && c->roster[e].ok) v.push_back(i);
    }
    return v;
}

std::vector<int> game_stages(int g)
{
    std::vector<int> v;
    const SessionContent *c = content();
    if (!c) return v;
    for (int i = 0; i < c->nstages; i++)
        if (c->stages[i].game == g && c->stages[i].ok) v.push_back(i);
    return v;
}

const char *cell_label(int cell)
{
    const SessionContent *c = content();
    return c && cell >= 0 && cell < c->ncells ? c->cells[cell].label : "-";
}

// A game picked: its fighters in place of the last game's (the first ones of its list), the reference stage.
void pick_game(int g, bool keep)
{
    S.game = g;
    const std::vector<int> cells = game_cells(g);
    for (int p = 0; p < NP; p++) {
        Port &q = S.port[p];
        bool ok = false;
        for (int c : cells) ok |= c == q.cell;
        if (!ok || !keep) q.cell = cells.empty() ? -1 : cells[(size_t)p % cells.size()];
    }
    if (!keep) S.stage = -1;
    bool sok = S.stage < 0;
    for (int st : game_stages(g)) sok |= st == S.stage;
    if (!sok) S.stage = -1;
}

// --- saved endings ---------------------------------------------------------------------------------------------------

std::string saved_dir()
{
    char d[1024];
    return sm_cache_path(d, sizeof d, "victory_matches") ? std::string(d) : std::string();
}

void scan_saved()
{
    S.saved.clear(), S.del_armed = -1;
    const std::string dir = saved_dir();
    if (dir.empty()) return;
    int n = 0;
    char **names = SDL_GlobDirectory(dir.c_str(), "*.smvs", 0, &n);
    for (int i = 0; names && i < n; i++) {
        Saved sv;
        sv.path = dir + "/" + names[i];
        FILE *f = fopen(sv.path.c_str(), "rb");
        if (!f) continue;
        const bool ok = fread(&sv.h, sizeof sv.h, 1, f) == 1 && sv.h.magic == BUMPER_VS_MAGIC;
        fclose(f);
        if (!ok) continue;
        sv.h.label[sizeof sv.h.label - 1] = sv.h.when[sizeof sv.h.when - 1] = 0;
        sv.playable = sv.h.version == BUMPER_VS_VERSION && sv.h.build == NETPLAY_BUILD_ID && sv.h.state_size == fsession_state_size();
        S.saved.push_back(sv);
    }
    SDL_free(names);
    std::sort(S.saved.begin(), S.saved.end(), [](const Saved &x, const Saved &y) { return x.path > y.path; });   // (newest first: the names are times)
}

// --- the choices' file -----------------------------------------------------------------------------------------------

void save_file()
{
    FILE *f = fopen(S.file.c_str(), "w");
    if (!f) return;
    const SessionContent *c = content();
    fprintf(f, "# the victory studio's choices (bumperstudio.cpp)\ngame = \"%s\"\nstage = \"%s\"\nlevel = %d\nstocks = %d\nnight = %s\nbackground = \"%s\"\nfast = %s\n",
            kManifestGameKeys[S.game], c && S.stage >= 0 ? c->stages[S.stage].label : "", S.level, S.stocks, S.night ? "true" : "false", S.bg, S.fast ? "true" : "false");
    fprintf(f, "day_transition = %d\npaper_entrance = %d\nplay_from = %d\nnight_narrator = %s\nnight_one_scene = %s\n", S.day_kind, S.paper_anim, S.from,
            S.narrator ? "true" : "false", S.one_scene ? "true" : "false");
    {
        const NsConfig *c = nightscene_config();
        fprintf(f, "variation = \"%s\"\n", nightvar_forced() >= 0 ? nightvar_key(nightvar_forced()) : "random");
        fprintf(f, "sc_lead = %d\nsc_tail = %d\nsc_slowmo = %g\nsc_track = %d\nsc_yaw = %g\nsc_tilt = %g\nsc_dist = %g\nsc_fovy = %g\nsc_vary = %s\n",
                c->lead, c->tail, (double)c->slowmo, c->track, (double)c->yaw, (double)c->tilt, (double)c->dist, (double)c->fovy, c->vary ? "true" : "false");
        fprintf(f, "pj_on = %s\npj_shape = %d\npj_count = %d\npj_spread = %g\npj_elev = %g\npj_dist = %g\npj_size = %g\npj_strength = %g\npj_blend = %d\npj_shade = %g\n"
                   "pj_facing = %g\npj_falloff = %g\npj_reach = %g\npj_tile = %s\n",
                c->proj ? "true" : "false", c->shape, c->count, (double)c->spread, (double)c->elev, (double)c->pdist, (double)c->size, (double)c->strength, c->blend,
                (double)c->shade, (double)c->facing, (double)c->falloff, (double)c->reach, c->tile ? "true" : "false");
        fprintf(f, "st_mats = %u\nst_plane_depth = %g\nst_plane_margin = %g\nst_bump_scale = %g\nst_behind = %s\nst_soft = %d\nst_soft_r = %g\n", c->mat_mask,
                (double)c->plane_depth, (double)c->plane_margin, (double)c->bump_scale, c->behind ? "true" : "false", c->soft, (double)c->soft_r);
        fprintf(f, "st_ch_tint = %g %g %g\nst_ch_rough = %g\nst_ch_warp = %g\nst_ch_env = %d\nst_br_tint = %g %g %g\nst_br_rough = %g\nst_br_angle = %g\nst_br_env = %g\nst_br_src = %d\n",
                (double)c->chrome_tint[0], (double)c->chrome_tint[1], (double)c->chrome_tint[2], (double)c->chrome_rough, (double)c->chrome_warp, c->chrome_env,
                (double)c->brush_tint[0], (double)c->brush_tint[1], (double)c->brush_tint[2], (double)c->brush_rough, (double)c->brush_angle, (double)c->brush_env, c->brush_env_src);
        const NightSphereCfg *sp = nightsphere_config();
        fprintf(f, "sp_radius = %g\nsp_intensity = %g\nsp_col = %g %g %g\nsp_reach = %g\nsp_shafts = %s\nsp_shaft_dens = %g\n", (double)sp->radius, (double)sp->intensity,
                (double)sp->col[0], (double)sp->col[1], (double)sp->col[2], (double)sp->reach, sp->shafts ? "true" : "false", (double)sp->shaft_dens);
        {
            const NightShadowCfg *sh = nightshadow_config();
            fprintf(f, "sh_light_h = %g\nsh_light_d = %g\nsh_soft = %g\nsh_intensity = %g\nsh_reach = %g\nsh_floor = %g %g %g\nsh_light_col = %g %g %g\n"
                       "sh_ambient = %g\nsh_fill = %g\nsh_place = %d %d %d\n",
                    (double)sh->light_h, (double)sh->light_d, (double)sh->soft, (double)sh->intensity, (double)sh->reach, (double)sh->floor[0], (double)sh->floor[1],
                    (double)sh->floor[2], (double)sh->light_col[0], (double)sh->light_col[1], (double)sh->light_col[2], (double)sh->ambient, (double)sh->fill,
                    (int)sh->place[0], (int)sh->place[1], (int)sh->place[2]);
        }
        const NsolConfig *sl = nightsol_config();
        fprintf(f, "sol_every = %d\nsol_bg = %d\nsol_speed = %g\nsol_window = %d\nsol_zoom = %g\nsol_stage = %d\n", sl->every, sl->bg, (double)sl->speed, sl->window, (double)sl->zoom,
                sl->stage ? 1 : 0);
        {
            const NvVoidConfig *v = nightvoid_config();
            fprintf(f, "void_edge = %d\nvoid_yaw = %g\nvoid_tilt = %g\nvoid_front = %g\nvoid_height = %g\nvoid_fovy = %g\nvoid_show = %d\n", v->edge, (double)v->yaw,
                    (double)v->tilt, (double)v->front, (double)v->height, (double)v->fovy, v->show);
        }
        const NrConfig *rw = nightrewind_config();
        fprintf(f, "rw_speed = %g\nrw_zoom = %g\nrw_look = %s\n", (double)rw->speed, (double)rw->zoom, rw->look ? "true" : "false");
    }
    {
        const NaConfig *a = nightant_config();
        const NfConfig *fl = nightflat_config();
        fprintf(f, "flat_zoom = %g\nflat_margin = %g\nflat_fighters = %s\n", (double)fl->zoom, (double)fl->margin, fl->fighters ? "true" : "false");
        {
            const NctConfig *ct = nightcutout_config();
            fprintf(f, "ct_count = %d\nct_hold = %d\nct_pal = %d\nct_border = %g\nct_shadow = %g\nct_grain = %g\nct_dutch = %g\nct_boil = %g\nct_shade = %g\n", ct->count,
                    ct->hold, ct->pal, (double)ct->border, (double)ct->shadow, (double)ct->grain, (double)ct->dutch, (double)ct->boil, (double)ct->shade);
        }
        fprintf(f, "ant_slowmo = %g\nant_fovy = %g\nant_height = %g\nant_tilt = %g\n", (double)a->slowmo, (double)a->fovy, (double)a->height, (double)a->tilt);
    }
    {
        const NmConfig *nm = nightmiss_config();
        fprintf(f, "nm_count = %d\nnm_slowmo = %g\nnm_gap = %g\nnm_lead = %d\nnm_tail = %d\n", nm->count, (double)nm->slowmo, (double)nm->gap, nm->lead, nm->tail);
    }
    {
        const NtConfig *t = nightterm_config();
        fprintf(f, "tm_cps = %g\ntm_delay = %d\ntm_text = %g %g %g\ntm_accent = %g %g %g\ntm_scan = %s\ntm_spin = %g\n", (double)t->cps, t->delay, (double)t->text[0],
                (double)t->text[1], (double)t->text[2], (double)t->accent[0], (double)t->accent[1], (double)t->accent[2], t->scanlines ? "true" : "false", (double)t->spin);
    }
    for (int p = 0; p < NP; p++)
        fprintf(f, "p%d = \"%s\"\np%d_cpu = %s\np%d_on = %s\n", p + 1, S.port[p].cell >= 0 ? cell_label(S.port[p].cell) : "", p + 1, S.port[p].cpu ? "true" : "false",
                p + 1, S.port[p].on ? "true" : "false");
    fclose(f);
}

// The scenes' keys (nightscene.h NsConfig): true when k is one.
bool scene_key(const char *k, const char *v, bool on)
{
    NsConfig *c = nightscene_config();
    const f32 f = (f32)atof(v);
    const int i = atoi(v);
    if (!strcmp(k, "scenes")) {   // (the old switch: on, the scenes every PLAY)
        if (on) nightvar_force(NV_SCENES);
    } else if (!strcmp(k, "variation")) {   // this PLAY's night variation (nightvar.h): a key, or "random"
        nightvar_force(-1);
        for (int vv = 0; vv < NV_COUNT; vv++)
            if (!strcmp(v, nightvar_key(vv))) nightvar_force(vv);
    }
    else if (!strncmp(k, "tm_", 3)) {   // the terminal variations' (nightterm.h)
        NtConfig *t = nightterm_config();
        if (!strcmp(k, "tm_cps")) t->cps = std::clamp(f, 4.0F, 400.0F);
        else if (!strcmp(k, "tm_delay")) t->delay = std::clamp(i, 0, 600);
        else if (!strcmp(k, "tm_text")) sscanf(v, "%f %f %f", &t->text[0], &t->text[1], &t->text[2]);
        else if (!strcmp(k, "tm_accent")) sscanf(v, "%f %f %f", &t->accent[0], &t->accent[1], &t->accent[2]);
        else if (!strcmp(k, "tm_scan")) t->scanlines = on;
        else if (!strcmp(k, "tm_spin")) t->spin = std::clamp(f, -360.0F, 360.0F);
        else return false;
    }
    else if (!strcmp(k, "void_edge")) nightvoid_config()->edge = std::clamp(i, 0, 2);
    else if (!strcmp(k, "void_yaw")) nightvoid_config()->yaw = std::clamp(f, 0.0F, 120.0F);
    else if (!strcmp(k, "void_tilt")) nightvoid_config()->tilt = std::clamp(f, -45.0F, 45.0F);
    else if (!strcmp(k, "void_front")) nightvoid_config()->front = std::clamp(f, 0.0F, 3.0F);
    else if (!strcmp(k, "void_height")) nightvoid_config()->height = std::clamp(f, -20.0F, 80.0F);
    else if (!strcmp(k, "void_fovy")) nightvoid_config()->fovy = std::clamp(f, 20.0F, 110.0F);
    else if (!strcmp(k, "void_show")) nightvoid_config()->show = std::clamp(i, 0, NV_VOID_SHOWS - 1);
    else if (!strcmp(k, "sc_lead")) c->lead = std::clamp(i, 10, 600);
    else if (!strcmp(k, "sc_tail")) c->tail = std::clamp(i, 10, 600);
    else if (!strcmp(k, "sc_slowmo")) c->slowmo = std::clamp(f, 0.05F, 1.0F);
    else if (!strcmp(k, "sc_track")) c->track = std::clamp(i, 0, NS_TRACKS - 1);
    else if (!strcmp(k, "sc_yaw")) c->yaw = f;
    else if (!strcmp(k, "sc_tilt")) c->tilt = f;
    else if (!strcmp(k, "sc_dist")) c->dist = std::clamp(f, 5.0F, 400.0F);
    else if (!strcmp(k, "sc_fovy")) c->fovy = std::clamp(f, 10.0F, 110.0F);
    else if (!strcmp(k, "sc_vary")) c->vary = on;
    else if (!strncmp(k, "sp_", 3)) {   // the light sphere's (nightsphere.h)
        NightSphereCfg *sp = nightsphere_config();
        if (!strcmp(k, "sp_radius")) sp->radius = std::clamp(f, 0.002F, 0.3F);
        else if (!strcmp(k, "sp_intensity")) sp->intensity = std::clamp(f, 0.1F, 30.0F);
        else if (!strcmp(k, "sp_col")) sscanf(v, "%f %f %f", &sp->col[0], &sp->col[1], &sp->col[2]);
        else if (!strcmp(k, "sp_reach")) sp->reach = std::clamp(f, 0.05F, 3.0F);
        else if (!strcmp(k, "sp_shafts")) sp->shafts = on;
        else if (!strcmp(k, "sp_shaft_dens")) sp->shaft_dens = std::clamp(f, 0.0F, 3.0F);
        else return false;
        nightsphere_touch();
    }
    else if (!strncmp(k, "sh_", 3)) {   // the shadow's (nightshadow.h)
        NightShadowCfg *sh = nightshadow_config();
        if (!strcmp(k, "sh_light_h")) sh->light_h = std::clamp(f, 1.05F, 6.0F);
        else if (!strcmp(k, "sh_light_d")) sh->light_d = std::clamp(f, 0.1F, 6.0F);
        else if (!strcmp(k, "sh_soft")) sh->soft = std::clamp(f, 0.0F, 0.5F);
        else if (!strcmp(k, "sh_intensity")) sh->intensity = std::clamp(f, 0.1F, 30.0F);
        else if (!strcmp(k, "sh_reach")) sh->reach = std::clamp(f, 0.1F, 20.0F);
        else if (!strcmp(k, "sh_floor")) sscanf(v, "%f %f %f", &sh->floor[0], &sh->floor[1], &sh->floor[2]);
        else if (!strcmp(k, "sh_light_col")) sscanf(v, "%f %f %f", &sh->light_col[0], &sh->light_col[1], &sh->light_col[2]);
        else if (!strcmp(k, "sh_ambient")) sh->ambient = std::clamp(f, 0.0F, 1.0F);
        else if (!strcmp(k, "sh_fill")) sh->fill = std::clamp(f, 0.1F, 1.0F);
        else if (!strcmp(k, "sh_place")) {
            int a = 1, b = 1, c2 = 1;
            sscanf(v, "%d %d %d", &a, &b, &c2);
            sh->place[0] = a != 0, sh->place[1] = b != 0, sh->place[2] = c2 != 0;
        } else return false;
        nightshadow_touch();
    }
    else if (!strcmp(k, "pj_on")) c->proj = on;
    else if (!strcmp(k, "pj_shape")) c->shape = std::clamp(i, 0, NS_SHAPES - 1);
    else if (!strcmp(k, "pj_count")) c->count = std::clamp(i, 1, NS_MAX_PROJ);
    else if (!strcmp(k, "pj_spread")) c->spread = f;
    else if (!strcmp(k, "pj_elev")) c->elev = f;
    else if (!strcmp(k, "pj_dist")) c->pdist = f;
    else if (!strcmp(k, "pj_size")) c->size = f;
    else if (!strcmp(k, "pj_strength")) c->strength = f;
    else if (!strcmp(k, "pj_blend")) c->blend = std::clamp(i, 0, NS_BLENDS - 1);
    else if (!strcmp(k, "pj_shade")) c->shade = f;
    else if (!strcmp(k, "pj_facing")) c->facing = f;
    else if (!strcmp(k, "pj_falloff")) c->falloff = f;
    else if (!strcmp(k, "pj_reach")) c->reach = f;
    else if (!strcmp(k, "pj_tile")) c->tile = on;
    else if (!strcmp(k, "st_mat")) c->mat_mask = 1u << std::clamp(i, 0, NS_MATS - 1);   // (the old single choice)
    else if (!strcmp(k, "st_mats")) c->mat_mask = (u32)atoi(v) & ((1u << NS_MATS) - 1u);
    else if (!strcmp(k, "st_ch_tint")) sscanf(v, "%f %f %f", &c->chrome_tint[0], &c->chrome_tint[1], &c->chrome_tint[2]);
    else if (!strcmp(k, "st_ch_rough")) c->chrome_rough = std::clamp(f, 0.0F, 1.0F);
    else if (!strcmp(k, "st_ch_warp")) c->chrome_warp = f;
    else if (!strcmp(k, "st_ch_env")) c->chrome_env = std::clamp(i, 0, NS_ENVS - 1);
    else if (!strcmp(k, "st_br_tint")) sscanf(v, "%f %f %f", &c->brush_tint[0], &c->brush_tint[1], &c->brush_tint[2]);
    else if (!strcmp(k, "st_br_rough")) c->brush_rough = std::clamp(f, 0.0F, 1.0F);
    else if (!strcmp(k, "st_br_angle")) c->brush_angle = f;
    else if (!strcmp(k, "st_br_env")) c->brush_env = std::clamp(f, 0.0F, 1.0F);
    else if (!strcmp(k, "st_br_src")) c->brush_env_src = std::clamp(i, 0, NS_ENVS - 1);
    else if (!strcmp(k, "st_plane_depth")) c->plane_depth = f;
    else if (!strcmp(k, "st_plane_margin")) c->plane_margin = f;
    else if (!strcmp(k, "st_soft")) c->soft = std::clamp(i, 0, NS_SOFTS - 1);
    else if (!strcmp(k, "st_soft_r")) c->soft_r = f;
    else if (!strcmp(k, "st_bump_scale")) c->bump_scale = f;
    else if (!strcmp(k, "st_behind")) c->behind = on;
    else if (!strcmp(k, "rw_speed")) nightrewind_config()->speed = std::clamp(f, 0.0F, 8.0F);
    else if (!strcmp(k, "rw_zoom")) nightrewind_config()->zoom = std::clamp(f, 0.3F, 3.0F);
    else if (!strcmp(k, "rw_look")) nightrewind_config()->look = on;
    else if (!strcmp(k, "ant_slowmo")) nightant_config()->slowmo = std::clamp(f, 0.05F, 1.0F);
    else if (!strcmp(k, "ant_fovy")) nightant_config()->fovy = std::clamp(f, 40.0F, 120.0F);
    else if (!strcmp(k, "ant_height")) nightant_config()->height = std::clamp(f, 0.0F, 20.0F);
    else if (!strcmp(k, "ant_tilt")) nightant_config()->tilt = std::clamp(f, 0.0F, 45.0F);
    else if (!strcmp(k, "flat_zoom")) nightflat_config()->zoom = std::clamp(f, 0.3F, 4.0F);
    else if (!strcmp(k, "flat_margin")) nightflat_config()->margin = std::clamp(f, 0.0F, 0.5F);
    else if (!strcmp(k, "flat_fighters")) nightflat_config()->fighters = on;
    else if (!strcmp(k, "nm_count")) nightmiss_config()->count = std::clamp(i, 1, NS_MAX_SCENES);
    else if (!strcmp(k, "nm_slowmo")) nightmiss_config()->slowmo = std::clamp(f, 0.05F, 1.0F);
    else if (!strcmp(k, "nm_gap")) nightmiss_config()->gap = std::clamp(f, 0.02F, 2.0F);
    else if (!strcmp(k, "nm_lead")) nightmiss_config()->lead = std::clamp(i, 20, 300);
    else if (!strcmp(k, "nm_tail")) nightmiss_config()->tail = std::clamp(i, 15, 200);
    else if (!strncmp(k, "ct_", 3)) {   // the cutout's (nightcutout.h)
        NctConfig *ct = nightcutout_config();
        if (!strcmp(k, "ct_count")) ct->count = std::clamp(i, 1, 8);
        else if (!strcmp(k, "ct_hold")) ct->hold = std::clamp(i, 30, 600);
        else if (!strcmp(k, "ct_pal")) ct->pal = std::clamp(i, 0, NCT_PALS - 1);
        else if (!strcmp(k, "ct_border")) ct->border = std::clamp(f, 0.0F, 24.0F);
        else if (!strcmp(k, "ct_shadow")) ct->shadow = std::clamp(f, 0.0F, 1.0F);
        else if (!strcmp(k, "ct_grain")) ct->grain = std::clamp(f, 0.0F, 1.0F);
        else if (!strcmp(k, "ct_dutch")) ct->dutch = std::clamp(f, 0.0F, 30.0F);
        else if (!strcmp(k, "ct_boil")) ct->boil = std::clamp(f, 0.0F, 4.0F);
        else if (!strcmp(k, "ct_shade")) ct->shade = std::clamp(f, 0.0F, 1.0F);
        else return false;
        nightcutout_restart();
    }
    else return nightsol_key(k, v);
    return true;
}

void load_file()
{
    size_t n = 0;
    char *t = (char *)SDL_LoadFile(S.file.c_str(), &n);
    if (!t) return;
    const SessionContent *c = content();
    std::string stage, fighter[NP];
    for (char *line = strtok(t, "\n"); line; line = strtok(nullptr, "\n")) {
        char k[32], v[96] = "";
        if (line[0] == '#' || sscanf(line, " %31[a-z0-9_] = %95[^\n]", k, v) < 2) continue;
        std::string sv = v;
        if (sv.size() >= 2 && sv.front() == '"') sv = sv.substr(1, sv.size() - 2);
        const bool on = sv == "true";
        if (!strcmp(k, "game")) {
            for (int g = 0; g < MGAME_COUNT; g++)
                if (sv == kManifestGameKeys[g]) S.game = g;
        } else if (!strcmp(k, "stage")) stage = sv;
        else if (!strcmp(k, "level")) S.level = atoi(v);
        else if (!strcmp(k, "stocks")) S.stocks = atoi(v);
        else if (!strcmp(k, "fast")) S.fast = on;
        else if (!strcmp(k, "night")) S.night = on;
        else if (!strcmp(k, "background")) snprintf(S.bg, sizeof S.bg, "%s", sv.c_str());
        else if (!strcmp(k, "day_transition")) S.day_kind = atoi(v) >= 0 && atoi(v) < (int)VTL_KINDS ? atoi(v) : -1;
        else if (!strcmp(k, "night_narrator")) S.narrator = on;
        else if (!strcmp(k, "night_one_scene")) S.one_scene = on;
        else if (scene_key(k, v, on)) {
        } else if (!strcmp(k, "play_from")) S.from = atoi(v) >= BUMPER_FROM_LAST_SECOND && atoi(v) <= BUMPER_FROM_VICTORY ? atoi(v) : BUMPER_FROM_LAST_SECOND;
        else if (!strcmp(k, "paper_entrance")) S.paper_anim = atoi(v) >= 0 && atoi(v) < PAPER_ANIMS ? atoi(v) : -1;
        else if (k[0] == 'p' && k[1] >= '1' && k[1] <= '0' + NP) {
            const int p = k[1] - '1';
            if (!k[2]) fighter[p] = sv;
            else if (!strcmp(k + 2, "_cpu")) S.port[p].cpu = on;
            else if (!strcmp(k + 2, "_on")) S.port[p].on = on;
        }
    }
    SDL_free(t);
    pick_game(S.game, false);
    for (int p = 0; p < NP; p++)
        for (int cell : game_cells(S.game))
            if (fighter[p] == cell_label(cell)) S.port[p].cell = cell;
    for (int st : game_stages(S.game))
        if (c && stage == c->stages[st].label) S.stage = st;
    if (S.level < CSS_CPU_LEVEL_MIN || S.level > CSS_CPU_LEVEL_MAX) S.level = CSS_CPU_LEVEL_DEFAULT;
    if (S.stocks < CSS_STOCKS_MIN || S.stocks > CSS_STOCKS_MAX) S.stocks = 1;
}

// --- the match -------------------------------------------------------------------------------------------------------

BumperVsStatus status()
{
    BumperVsStatus st;
    memset(&st, 0, sizeof st);
    st.phase = -1, st.winner = -1;
    if (S.env.match.status) S.env.match.status(S.env.match.user, &st);
    return st;
}

void start_match()
{
    BumperVsSetup v;
    memset(&v, 0, sizeof v);
    v.game = S.game, v.level = S.level, v.stocks = S.stocks, v.stage = S.stage, v.night = S.night, v.fast = S.fast;
    for (int p = 0; p < NP; p++) {
        const Port &q = S.port[p];
        if (!q.on || q.cell < 0) continue;
        if (q.cpu) v.cpu |= (u8)(1u << v.n);
        v.cells[v.n++] = q.cell;
    }
    if (v.n < 2) {
        snprintf(S.status, sizeof S.status, "a match needs two fighters");
        return;
    }
    const bool ok = S.env.match.start && S.env.match.start(S.env.match.user, &v);
    snprintf(S.status, sizeof S.status, ok ? "match started: %s" : "the match didn't start (%s: its data open? a session already running?)", kGameLabel[S.game]);
    save_file();
}

// The match's area: the window's top left, 16:9, as wide as the room the panel leaves (display units: ImGui's).
void match_area(const ImGuiIO &io, f32 panel_w, f32 *w, f32 *h)
{
    *w = io.DisplaySize.x - panel_w;
    *h = *w * 9.0F / 16.0F;
    const f32 maxh = io.DisplaySize.y - 150.0F;
    if (*h > maxh) *h = maxh, *w = *h * 16.0F / 9.0F;
}

void set_rect(const ImGuiIO &io, f32 w, f32 h)
{
    if (!S.env.match.set_rect) return;
    const f32 sx = io.DisplayFramebufferScale.x > 0.0F ? io.DisplayFramebufferScale.x : 1.0F;
    const f32 sy = io.DisplayFramebufferScale.y > 0.0F ? io.DisplayFramebufferScale.y : 1.0F;
    const s32 fh = (s32)(io.DisplaySize.y * sy + 0.5F);
    const s32 pw = (s32)(w * sx + 0.5F), ph = (s32)(h * sy + 0.5F);
    S.env.match.set_rect(S.env.match.user, 0, fh - ph, pw, ph);   // (GL px, origin bottom left)
}

// A night image's preview (loaded once, a small copy).
const VS::Thumb *thumb(const char *name)
{
    for (const VS::Thumb &t : S.thumbs)
        if (t.name == name) return &t;
    VS::Thumb t;
    t.name = name;
    char path[1300];
    if (!nightpool_song_art_path(name, path, sizeof path)) snprintf(path, sizeof path, "%s/%s", nightpool_dir(NIGHT_IMAGE), name);   // ("song:<id>": a library song's art)
    int w = 0, h = 0, ch = 0;
    u8 *px = stbi_load(path, &w, &h, &ch, 4);
    if (px) {   // (a nearest-sampled copy at most 128 wide: the list's preview)
        const int tw = w > 128 ? 128 : w, th = (int)((f32)h * (f32)tw / (f32)w + 0.5F);
        std::vector<u8> small((size_t)tw * (th > 0 ? th : 1) * 4);
        for (int y = 0; y < th; y++)
            for (int x = 0; x < tw; x++)
                memcpy(&small[((size_t)y * tw + x) * 4], &px[((size_t)(y * h / th) * w + (size_t)(x * w / tw)) * 4], 4);
        t.img = mesh_image_update(nullptr, small.data(), (u32)tw, (u32)(th > 0 ? th : 1)), t.w = tw, t.h = th;
        stbi_image_free(px);
    }
    S.thumbs.push_back(t);
    return &S.thumbs.back();
}

// A library song as a night jingle choice (nightpool.h: "song:<id>"): its art, a checkbox, "title - artist". Returns the checkbox's click.
bool lib_song_row(const SongLibSong *so, bool *on)
{
    char ref[NIGHT_NAME_MAX], lb[160];
    snprintf(ref, sizeof ref, "song:%s", so->id);
    snprintf(lb, sizeof lb, "%s%s%s###%s", so->title[0] ? so->title : so->id, so->artist[0] ? " \xe2\x80\x94 " : "", so->artist, so->id);
    const VS::Thumb *t = thumb(ref);
    if (t && t->img) {
        ImGui::Image((ImTextureID)mesh_image_native(t->img), ImVec2(24.0F, 24.0F));
        ImGui::SameLine();
    }
    return ImGui::Checkbox(lb, on);
}

void night_import(const char *path)
{
    char err[300] = "";
    s32 kind = -1;
    if (nightpool_import(path, &kind, err, sizeof err)) {
        const char *b = strrchr(path, '/');
        snprintf(S.status, sizeof S.status, "night %s added: %s", nightpool_kind_name(kind), b ? b + 1 : path);
    } else {
        snprintf(S.status, sizeof S.status, "%s", err);
    }
}

// The night picture's image playlists (nightplaylist.h): which images, how many KO scenes, which jingles; and the image editor (the fighters'
// bounds box, the snapshot camera, normal or bump, the occlusion mask) over the last PLAY's pose. Saved at once to playlists.toml; the editor's
// settings to the image's sidecar and mask on its SAVE.
struct PlEd {
    char name[NIGHT_NAME_MAX] = "";   // the image being edited ("": none yet)
    NpImage side;
    std::vector<u8> mask;             // 960 x 720, 255: the image covers the fighters
    bool loaded = false, dirty = false, need_render = true, need_ov = true, pose = false;
    MeshImage *prev = nullptr, *ov = nullptr;
    bool paint = false, erase = false, show_mask = true;
    f32 brush = 36.0F;
    int drag = 0;   // bounds drag: 1 move, 2 scale
};
PlEd PE;

void pl_open_image(const char *name)
{
    snprintf(PE.name, sizeof PE.name, "%s", name);
    nightpl_image_load(name, &PE.side);
    PE.mask.assign((size_t)NIGHTPIC_W * NIGHTPIC_H, 0);
    char mp[1400];
    nightpl_mask_path(name, mp, sizeof mp);
    int w = 0, h = 0, ch = 0;
    if (u8 *px = stbi_load(mp, &w, &h, &ch, 4)) {
        for (int y = 0; y < NIGHTPIC_H; y++)
            for (int x = 0; x < NIGHTPIC_W; x++) {
                const u8 *q = &px[((size_t)std::min(h - 1, y * h / NIGHTPIC_H) * (size_t)w + (size_t)std::min(w - 1, x * w / NIGHTPIC_W)) * 4];
                PE.mask[(size_t)y * NIGHTPIC_W + (size_t)x] = (u8)(((int)q[0] + q[1] + q[2]) / 3 * q[3] / 255);
            }
        stbi_image_free(px);
    }
    PE.loaded = true, PE.dirty = false, PE.need_render = PE.need_ov = true;
}

void pl_save_image()
{
    nightpl_image_save(PE.name, &PE.side);
    char mp[1400];
    nightpl_mask_path(PE.name, mp, sizeof mp);
    bool any = false;
    for (u8 v : PE.mask) any |= v != 0;
    if (any) {
        std::vector<u8> rgba((size_t)NIGHTPIC_W * NIGHTPIC_H * 4);
        for (size_t i = 0; i < PE.mask.size(); i++) rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = PE.mask[i], rgba[i * 4 + 3] = 255;
        rm_write_png(mp, rgba.data(), NIGHTPIC_W, NIGHTPIC_H);
    } else {
        SDL_RemovePath(mp);
    }
    PE.dirty = false;
    snprintf(S.status, sizeof S.status, "saved %s (sidecar%s)", PE.name, any ? " and mask" : "");
}

// (an empty list means "all": ticking none of them narrows nothing; unticking one of "all" lists every other first, as nightvar_set_jingle)
bool pl_member(char (*list)[NIGHT_NAME_MAX], s32 &n, s32 max, const NightEntry *all, s32 nall, const char *name, bool want)
{
    s32 at = -1;
    for (s32 j = 0; j < n; j++)
        if (!strcmp(list[j], name)) at = j;
    if (!n) {
        if (want) return false;
        for (s32 i = 0; i < nall && n < max; i++)
            if (strcmp(all[i].name, name)) snprintf(list[n++], NIGHT_NAME_MAX, "%s", all[i].name);
        return true;
    }
    if (want && at < 0 && n < max) return snprintf(list[n++], NIGHT_NAME_MAX, "%s", name), true;
    if (!want && at >= 0 && n > 1) {
        for (s32 j = at; j + 1 < n; j++) memcpy(list[j], list[j + 1], NIGHT_NAME_MAX);
        return n--, true;
    }
    return false;
}

void pl_editor()
{
    static NightEntry im[NIGHT_MAX];
    const s32 nim = nightpool_list(NIGHT_IMAGE, im, NIGHT_MAX);
    ImGui::SeparatorText("Night: image editor");
    if (!nim) {
        ImGui::TextDisabled("no images yet");
        return;
    }
    if (!PE.loaded && nim) pl_open_image(im[0].name);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ImGui::BeginCombo("##ed_img", PE.name)) {
        for (s32 i = 0; i < nim; i++)
            if (ImGui::Selectable(im[i].name, !strcmp(im[i].name, PE.name))) pl_open_image(im[i].name);
        for (s32 i = 0; i < nightpl_count(); i++)   // (the playlists' crop entries: "file#2")
            for (s32 k = 0; k < nightpl_get(i)->nimages; k++) {
                const char *en = nightpl_get(i)->images[k];
                if (strchr(en, '#') && ImGui::Selectable(en, !strcmp(en, PE.name))) pl_open_image(en);
            }
        ImGui::EndCombo();
    }
    if (PE.need_render) {
        PE.pose = nightpic_edit_render(PE.name, &PE.side, PE.mask.data(), &PE.prev);
        PE.need_render = false;
    }
    if (PE.need_ov) {
        std::vector<u8> ov((size_t)NIGHTPIC_W * NIGHTPIC_H * 4, 0);
        for (size_t i = 0; i < PE.mask.size(); i++) ov[i * 4] = 255, ov[i * 4 + 1] = 40, ov[i * 4 + 2] = 90, ov[i * 4 + 3] = (u8)(PE.mask[i] * 110 / 255);
        PE.ov = mesh_image_update(PE.ov, ov.data(), NIGHTPIC_W, NIGHTPIC_H);
        PE.need_ov = false;
    }
    const f32 W = ImGui::GetContentRegionAvail().x - 4.0F, H = W * (f32)NIGHTPIC_H / (f32)NIGHTPIC_W;
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), p1(p0.x + W, p0.y + H);
    if (PE.prev) ImGui::GetWindowDrawList()->AddImage((ImTextureID)mesh_image_native(PE.prev), p0, p1);
    if (PE.show_mask && PE.ov) ImGui::GetWindowDrawList()->AddImage((ImTextureID)mesh_image_native(PE.ov), p0, p1);
    ImGui::InvisibleButton("##ed_area", ImVec2(W, H));
    const ImVec2 mp = ImGui::GetIO().MousePos;
    const f32 mx = (mp.x - p0.x) / W, my = (mp.y - p0.y) / H;   // (fractions of the picture)
    ImDrawList *dl = ImGui::GetWindowDrawList();
    NpImage &sd = PE.side;
    ImVec2 b0(0, 0), b1(0, 0);
    if (sd.has_bounds) {
        b0 = ImVec2(p0.x + (sd.bx - sd.bscale * 0.5F) * W, p0.y + (sd.by - sd.bscale * 0.5F) * H);
        b1 = ImVec2(p0.x + (sd.bx + sd.bscale * 0.5F) * W, p0.y + (sd.by + sd.bscale * 0.5F) * H);
        dl->AddRect(b0, b1, IM_COL32(80, 220, 255, 255), 0, 0, 2.0F);
        dl->AddRectFilled(ImVec2(b1.x - 8, b1.y - 8), ImVec2(b1.x + 8, b1.y + 8), IM_COL32(80, 220, 255, 255));
    }
    if (ImGui::IsItemActivated() && !PE.paint && sd.has_bounds) {
        const bool corner = fabsf(mp.x - b1.x) < 12.0F && fabsf(mp.y - b1.y) < 12.0F;
        PE.drag = corner ? 2 : (mp.x > b0.x && mp.x < b1.x && mp.y > b0.y && mp.y < b1.y) ? 1 : 0;
    }
    if (ImGui::IsItemActive()) {
        if (PE.paint) {
            const f32 r = PE.brush, cx = mx * NIGHTPIC_W, cy = my * NIGHTPIC_H;
            const int x0 = std::max(0, (int)(cx - r)), x1 = std::min(NIGHTPIC_W - 1, (int)(cx + r)), y0 = std::max(0, (int)(cy - r)), y1 = std::min(NIGHTPIC_H - 1, (int)(cy + r));
            for (int y = y0; y <= y1; y++)
                for (int x = x0; x <= x1; x++)
                    if (((f32)x - cx) * ((f32)x - cx) + ((f32)y - cy) * ((f32)y - cy) <= r * r) PE.mask[(size_t)y * NIGHTPIC_W + (size_t)x] = PE.erase ? 0 : 255;
            PE.need_ov = PE.dirty = true;
        } else if (PE.drag == 1) {
            sd.bx = SDL_clamp(sd.bx + ImGui::GetIO().MouseDelta.x / W, 0.0F, 1.0F), sd.by = SDL_clamp(sd.by + ImGui::GetIO().MouseDelta.y / H, 0.0F, 1.0F), PE.dirty = true;
        } else if (PE.drag == 2) {
            sd.bscale = SDL_clamp(sd.bscale + ImGui::GetIO().MouseDelta.x / W * 2.0F, 0.05F, 2.0F), PE.dirty = true;
        }
    }
    if (ImGui::IsItemDeactivated() && (PE.paint || PE.drag)) PE.need_render = true, PE.drag = 0;   // (the composite again once the stroke / drag ends: it costs a moment)
    if (PE.paint && ImGui::IsItemHovered()) dl->AddCircle(mp, PE.brush * W / (f32)NIGHTPIC_W, IM_COL32(255, 255, 255, 220), 24);
    ImGui::TextDisabled("%s", PE.pose ? "over the last PLAY's pose" : "no pose kept: PLAY a night match first (the fighters show then)");
    if (ImGui::RadioButton("bounds (drag the box, its corner scales)", !PE.paint)) PE.paint = false;
    if (ImGui::RadioButton("mask brush", PE.paint)) PE.paint = true;
    if (PE.paint) {
        ImGui::SameLine();
        ImGui::Checkbox("erase", &PE.erase);
        ImGui::SameLine();
        ImGui::Checkbox("show", &PE.show_mask);
        ImGui::SetNextItemWidth(160.0F);
        ImGui::SliderFloat("brush (px)", &PE.brush, 4.0F, 160.0F, "%.0f");
        ImGui::SameLine();
        if (ImGui::SmallButton("clear mask")) std::fill(PE.mask.begin(), PE.mask.end(), (u8)0), PE.need_ov = PE.need_render = PE.dirty = true;
        ImGui::TextDisabled("white where the image covers the fighters (a pillar, a table's edge)");
    }
    bool cr = sd.has_crop;
    if (ImGui::Checkbox("crop (a 4:3 window onto the image)", &cr)) {
        sd.has_crop = cr;
        if (cr && sd.cw <= 0.0F) sd.cx = sd.cy = 0.0F, sd.cw = 0.5F;
        PE.dirty = PE.need_render = true;
    }
    if (sd.has_crop) {
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6F);
        bool c = ImGui::SliderFloat("left##cx", &sd.cx, 0.0F, 1.0F, "%.3f");
        c |= ImGui::SliderFloat("top##cy", &sd.cy, 0.0F, 1.0F, "%.3f");
        c |= ImGui::SliderFloat("width##cw", &sd.cw, 0.05F, 1.0F, "%.3f");
        if (c) PE.dirty = PE.need_render = true;
        ImGui::TextDisabled("fractions of the image's width / height; the height follows (4:3). The mask is in the composed picture.");
    }
    bool b = sd.has_bounds;
    if (ImGui::Checkbox("fighters bounded to a box", &b)) {
        sd.has_bounds = b;
        if (b && sd.bscale >= 1.0F) sd.bx = sd.by = 0.5F, sd.bscale = 0.6F;
        PE.dirty = PE.need_render = true;
    }
    if (sd.has_bounds) {
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6F);
        bool c = ImGui::SliderFloat("x##bx", &sd.bx, 0.0F, 1.0F, "%.2f");
        c |= ImGui::SliderFloat("y##by", &sd.by, 0.0F, 1.0F, "%.2f");
        c |= ImGui::SliderFloat("size##bs", &sd.bscale, 0.05F, 1.5F, "%.2f");
        if (c) PE.dirty = PE.need_render = true;
    }
    bool c = ImGui::SliderFloat("camera yaw", &sd.yaw, -90.0F, 90.0F, "%+.0f deg");
    c |= ImGui::SliderFloat("camera pitch", &sd.pitch, -45.0F, 60.0F, "%+.0f deg");
    if (c) PE.dirty = true;
    ImGui::TextDisabled("(from the shot's own: the camera shows at the next PLAY)");
    int r = sd.bump ? 1 : 0;
    ImGui::TextUnformatted("fighters:");
    ImGui::SameLine();
    bool rc = ImGui::RadioButton("normal", &r, 0);
    ImGui::SameLine();
    rc |= ImGui::RadioButton("metallic bump", &r, 1);
    if (rc) sd.bump = r == 1, PE.dirty = PE.need_render = true;
    if (ImGui::Button(PE.dirty ? "save image settings *" : "save image settings")) pl_save_image();
    ImGui::SameLine();
    if (ImGui::Button("revert")) pl_open_image(PE.name);
}

void playlists_panel()
{
    ImGui::SeparatorText("Night: picture playlists");
    static NightEntry im[NIGHT_MAX], jn[NIGHT_MAX];
    const s32 nim = nightpool_list(NIGHT_IMAGE, im, NIGHT_MAX), njn = nightpool_list(NIGHT_JINGLE, jn, NIGHT_MAX);
    const s32 np = nightpl_count();
    if (!np) {
        ImGui::TextDisabled("no playlists: every match uses all the switched-on images and any jingle");
        if (ImGui::Button("start playlists")) nightpl_add("all images"), nightpl_save();
    }
    bool chg = false;
    s32 del = -1;
    for (s32 i = 0; i < np; i++) {
        NpPlaylist *p = nightpl_get(i);
        ImGui::PushID(1000 + i);
        char hd[120];
        snprintf(hd, sizeof hd, "%s  (weight %.1f, %s)###pl", p->name, (double)p->weight, p->nimages ? "listed images" : "all images");
        if (ImGui::CollapsingHeader(hd)) {
            ImGui::SetNextItemWidth(200.0F);
            chg |= ImGui::InputText("name", p->name, sizeof p->name);
            ImGui::SetNextItemWidth(120.0F);
            chg |= ImGui::DragFloat("weight", &p->weight, 0.05F, 0.0F, 100.0F, "%.2f");
            ImGui::SetNextItemWidth(120.0F);
            chg |= ImGui::SliderInt("pictures", &p->pictures, 0, 8, p->pictures ? "%d KO scenes" : "all KO scenes");
            ImGui::TextDisabled("images (none ticked: all)");
            for (s32 k = 0; k < nim; k++) {
                ImGui::PushID(k);
                bool in = false;
                for (s32 j = 0; j < p->nimages; j++) in |= !strcmp(p->images[j], im[k].name);
                if (ImGui::Checkbox("##in", &in)) chg |= pl_member(p->images, p->nimages, NP_MAX_IMAGES, im, nim, im[k].name, in);
                ImGui::SameLine();
                if (ImGui::SmallButton("edit")) pl_open_image(im[k].name);
                ImGui::SameLine();
                ImGui::TextUnformatted(im[k].name);
                ImGui::SameLine();
                if (ImGui::SmallButton("+crop") && p->nimages < NP_MAX_IMAGES) {   // a new crop entry of this file (the next free number), editable below
                    s32 id = 1;
                    char en[NIGHT_NAME_MAX];
                    for (bool again = true; again; id++) {
                        snprintf(en, sizeof en, "%s#%d", im[k].name, (int)id);
                        again = false;
                        for (s32 j = 0; j < p->nimages; j++) again |= !strcmp(p->images[j], en);
                    }
                    snprintf(p->images[p->nimages++], NIGHT_NAME_MAX, "%s", en);
                    NpImage ni;
                    nightpl_image_load(en, &ni);
                    ni.has_crop = true, ni.cx = ni.cy = 0.0F, ni.cw = 0.5F;
                    nightpl_image_save(en, &ni);
                    pl_open_image(en);
                    chg = true;
                }
                ImGui::PopID();
            }
            for (s32 k = 0; k < p->nimages; k++) {   // the crop entries
                if (!strchr(p->images[k], '#')) continue;
                ImGui::PushID(500 + k);
                if (ImGui::SmallButton("edit")) pl_open_image(p->images[k]);
                ImGui::SameLine();
                if (ImGui::SmallButton("remove") && p->nimages > 1) {
                    for (s32 j = k; j + 1 < p->nimages; j++) memcpy(p->images[j], p->images[j + 1], NIGHT_NAME_MAX);
                    p->nimages--, chg = true, k--;
                }
                ImGui::SameLine();
                ImGui::TextUnformatted(p->images[k]);
                ImGui::PopID();
            }
            ImGui::TextDisabled("jingles (none ticked: any; narrows the variation's)");
            for (s32 k = 0; k < njn; k++) {
                bool in = p->njingles && nightpl_has_jingle(p, jn[k].name);
                if (ImGui::Checkbox(jn[k].name, &in)) chg |= pl_member(p->jingles, p->njingles, NP_MAX_JINGLES, jn, njn, jn[k].name, in);
            }
            const SongLib *lib = nightpool_songlib();
            if (lib && lib->nsongs) {   // (library songs: in the pool only where a list names them)
                ImGui::TextDisabled("library songs (only when ticked)");
                ImGui::BeginChild("##plib", ImVec2(420.0F, 140.0F), ImGuiChildFlags_Borders);
                for (s32 k = 0; k < lib->nsongs; k++) {
                    char ref[NIGHT_NAME_MAX];
                    snprintf(ref, sizeof ref, "song:%s", lib->songs[k].id);
                    bool in = p->njingles && nightpl_has_jingle(p, ref);
                    ImGui::PushID(k);
                    if (lib_song_row(&lib->songs[k], &in)) {
                        if (!p->njingles && in) snprintf(p->jingles[p->njingles++], NIGHT_NAME_MAX, "%s", ref), chg = true;
                        else chg |= pl_member(p->jingles, p->njingles, NP_MAX_JINGLES, jn, njn, ref, in);
                    }
                    ImGui::PopID();
                }
                ImGui::EndChild();
            }
            if (ImGui::SmallButton("remove this playlist")) del = i;
        }
        ImGui::PopID();
    }
    if (np && np < NP_MAX_PLAYLISTS && ImGui::Button("add playlist")) nightpl_add("new playlist"), chg = true;
    if (del >= 0) nightpl_remove(del), chg = true;
    if (chg) nightpl_save();
    pl_editor();
}

// The shadow's look (nightshadow.h): where the light stands, its softness and colour, the floor, the shadow's size and the placements a shot
// may pick. A change makes the shots build again.
void shadow_panel()
{
    NightShadowCfg *c = nightshadow_config();
    if (!ImGui::TreeNode("Night: shadow")) return;
    ImGui::Indent();
    ImGui::PushItemWidth(260.0F);
    bool chg = ImGui::SliderFloat("light height (x the fighters' height)", &c->light_h, 1.05F, 6.0F, "%.2f");
    chg |= ImGui::SliderFloat("light in front (x the fighters' height)", &c->light_d, 0.1F, 6.0F, "%.2f");
    chg |= ImGui::SliderFloat("light size (softness)", &c->soft, 0.0F, 0.5F, "%.3f");
    chg |= ImGui::SliderFloat("light intensity", &c->intensity, 0.1F, 30.0F, "%.2f", ImGuiSliderFlags_Logarithmic);
    chg |= ImGui::SliderFloat("reach (half light at, x height)", &c->reach, 0.1F, 20.0F, "%.2f", ImGuiSliderFlags_Logarithmic);
    chg |= ImGui::ColorEdit3("light colour", c->light_col);
    chg |= ImGui::ColorEdit3("floor colour", c->floor);
    chg |= ImGui::SliderFloat("shadow darkness (what it keeps)", &c->ambient, 0.0F, 0.5F, "%.3f");
    chg |= ImGui::SliderFloat("shadow length (of the frame's height)", &c->fill, 0.1F, 1.0F, "%.2f");
    ImGui::TextUnformatted("placements a shot may pick:");
    ImGui::SameLine(), chg |= ImGui::Checkbox("centre", &c->place[NSH_CENTER]);
    ImGui::SameLine(), chg |= ImGui::Checkbox("left", &c->place[NSH_LEFT]);
    ImGui::SameLine(), chg |= ImGui::Checkbox("right", &c->place[NSH_RIGHT]);
    ImGui::PopItemWidth();
    if (ImGui::Button("defaults")) nightshadow_defaults(c), chg = true;
    ImGui::Unindent();
    ImGui::TreePop();
    if (chg) nightshadow_touch(), save_file();
}

// The light sphere's look (nightsphere.h): the sphere's size, the light and its reach, the shafts. A change makes the shots build again.
void sphere_panel()
{
    NightSphereCfg *c = nightsphere_config();
    if (!ImGui::TreeNode("Night: light sphere")) return;
    ImGui::Indent();
    ImGui::PushItemWidth(260.0F);
    bool chg = ImGui::SliderFloat("sphere radius (of the camera's distance)", &c->radius, 0.002F, 0.3F, "%.3f", ImGuiSliderFlags_Logarithmic);
    chg |= ImGui::SliderFloat("light intensity", &c->intensity, 0.1F, 30.0F, "%.2f", ImGuiSliderFlags_Logarithmic);
    chg |= ImGui::ColorEdit3("light colour", c->col);
    chg |= ImGui::SliderFloat("reach (half light at)", &c->reach, 0.05F, 3.0F, "%.2f", ImGuiSliderFlags_Logarithmic);
    chg |= ImGui::Checkbox("light shafts", &c->shafts);
    ImGui::BeginDisabled(!c->shafts);
    chg |= ImGui::SliderFloat("shaft strength", &c->shaft_dens, 0.0F, 3.0F, "%.2f");
    ImGui::EndDisabled();
    ImGui::PopItemWidth();
    if (ImGui::Button("defaults")) nightsphere_defaults(c), chg = true;
    ImGui::Unindent();
    ImGui::TreePop();
    if (chg) nightsphere_touch(), save_file();
}

void flat_panel()
{
    ImGui::SeparatorText("Night: flat (straight on)");
    NfConfig *fl = nightflat_config();
    bool chg = ImGui::SliderFloat("zoom##flat", &fl->zoom, 0.3F, 4.0F, "%.2f");
    chg |= ImGui::SliderFloat("margin##flat", &fl->margin, 0.0F, 0.5F, "%.2f");
    chg |= ImGui::Checkbox("widen to where the fighters went##flat", &fl->fighters);
    if (ImGui::Button("defaults##flat")) nightflat_defaults(fl), chg = true;
    ImGui::TextDisabled("no perspective; the stage without its background (the void's split and its parts table)");
    if (chg) nightflat_restart(), save_file();
}

// The ant's view (nightant.h): the slow motion, the lens, the camera's lean off straight up (or the floor camera's height).
void ant_panel()
{
    ImGui::SeparatorText("Night: ant's view");
    NaConfig *a = nightant_config();
    bool chg = ImGui::SliderFloat("slow motion (x)##ant", &a->slowmo, 0.05F, 1.0F, "%.2f");
    chg |= ImGui::SliderFloat("lens (fov, degrees)##ant", &a->fovy, 40.0F, 120.0F, "%.0f");
    chg |= ImGui::SliderFloat("off straight up (degrees; 0: the floor camera)##ant", &a->tilt, 0.0F, 45.0F, "%.0f");
    if (a->tilt <= 0.0F) chg |= ImGui::SliderFloat("height over the floor (% of stage width)##ant", &a->height, 0.0F, 10.0F, "%.1f");
    if (ImGui::Button("defaults##ant")) nightant_defaults(a), chg = true;
    ImGui::TextDisabled("the windows are chosen from the match log when the results open (variation: ant's view)");
    if (chg) save_file();
}

// The near-miss variation's settings (nightmiss.h): how many moments, their slow motion, the widest gap that counts and the scene's lead and tail.
void nearmiss_panel()
{
    NmConfig *c = nightmiss_config();
    ImGui::SeparatorText("Night: near miss");
    bool chg = ImGui::SliderInt("moments##nm", &c->count, 1, NS_MAX_SCENES);
    chg |= ImGui::SliderFloat("slow motion over the closest tick (x)##nm", &c->slowmo, 0.05F, 1.0F, "%.2f");
    chg |= ImGui::SliderFloat("widest gap (of the opponent's height)##nm", &c->gap, 0.02F, 2.0F, "%.2f");
    chg |= ImGui::SliderInt("lead (ticks before)##nm", &c->lead, 20, 300);
    chg |= ImGui::SliderInt("tail (ticks after)##nm", &c->tail, 15, 200);
    if (ImGui::Button("defaults##nm")) nightmiss_defaults(c), chg = true;
    ImGui::TextDisabled("the moves that came closest without landing, the opponent not shielding or intangible; chosen from the match log when the results open");
    if (chg) save_file();
}

// The solitaire variation's settings (nightsol.h): the cascade's look.
void solitaire_panel()
{
    NsolConfig *c = nightsol_config();
    if (!ImGui::TreeNode("solitaire: settings")) return;
    ImGui::Indent();
    bool chg = false;
    static const char *const kBg[] = { "black", "felt green" };
    ImGui::PushItemWidth(180.0F);
    chg |= ImGui::SliderInt("draw every Nth frame", &c->every, 1, 12);
    chg |= ImGui::Combo("background", &c->bg, kBg, NSOL_BGS);
    chg |= ImGui::SliderFloat("speed (ticks a frame)", &c->speed, 0.25F, 6.0F, "%.2f");
    chg |= ImGui::SliderInt("replayed stretch (ticks)", &c->window, 120, 1800);
    chg |= ImGui::SliderFloat("zoom (1: the framed area just fits)", &c->zoom, 0.4F, 2.0F, "%.2f");
    chg |= ImGui::Checkbox("frame the stage too", &c->stage);
    ImGui::PopItemWidth();
    ImGui::TextDisabled("the busiest stretch of the match; the fighters never clear, so they trail");
    ImGui::Unindent();
    ImGui::TreePop();
    if (chg) save_file();
}

// The night screen's variations (nightvar.h): what this PLAY shows (one, or the weighted pick), each one's weight and odds, the jingles
// each may play. Saved at once to data_night/victory/night/variations.toml (the game's own: live play picks by it too).
// The rewind variation's settings (nightrewind.h): the speed (automatic: the match's length over ~25 s, held to 2..4x), the camera's distance
// and the tape look. Every change shows at once while the rewind is on screen.
void rewind_panel()
{
    NrConfig *c = nightrewind_config();
    if (!ImGui::TreeNode("rewind: settings")) return;
    ImGui::Indent();
    bool chg = false;
    u32 len = 0;
    const f32 now = nightrewind_speed_now(&len);
    ImGui::PushItemWidth(180.0F);
    chg |= ImGui::SliderFloat("speed (0: automatic)", &c->speed, 0.0F, 8.0F, c->speed > 0.0F ? "%.1fx" : "auto");
    chg |= ImGui::SliderFloat("camera distance (1: frames the stage)", &c->zoom, 0.3F, 2.0F, "%.2f");
    ImGui::PopItemWidth();
    chg |= ImGui::Checkbox("tape look (scanlines, a little desaturation, vignette)", &c->look);
    if (len) ImGui::TextDisabled("last match: %u ticks, %.1fx = %.0f s of results", (unsigned)len, (double)now, (double)((f32)len / now / 60.0F));
    ImGui::TextDisabled("the whole match backwards from the decision, then it starts over; zoom applies from the next PLAY");
    ImGui::Unindent();
    ImGui::TreePop();
    if (chg) save_file();
}

void beats_panel() { nightbeat_editor_panel(S.env.audio); }   // (nightbeat_ui.cpp)

// The cutout variation's settings (nightcutout.h): the stills, the paper look. Every change shows at once while the cutout is on screen.
void cutout_panel()
{
    NctConfig *c = nightcutout_config();
    if (!ImGui::TreeNode("cutout: settings")) return;
    ImGui::Indent();
    bool chg = false;
    static const char *const kPal[] = { "player colours (red, blue, yellow, green)", "poster (pink, teal, orange, violet)" };
    ImGui::PushItemWidth(180.0F);
    chg |= ImGui::SliderInt("stills (at most)", &c->count, 1, 8);
    chg |= ImGui::SliderInt("each shown (ticks)", &c->hold, 30, 600);
    chg |= ImGui::Combo("paper colours", &c->pal, kPal, NCT_PALS);
    chg |= ImGui::SliderFloat("cut border (px of 720)", &c->border, 0.0F, 24.0F, "%.1f");
    chg |= ImGui::SliderFloat("drop shadow", &c->shadow, 0.0F, 1.0F, "%.2f");
    chg |= ImGui::SliderFloat("paper grain", &c->grain, 0.0F, 1.0F, "%.2f");
    chg |= ImGui::SliderFloat("layer shading", &c->shade, 0.0F, 1.0F, "%.2f");
    chg |= ImGui::SliderFloat("largest camera roll (degrees)", &c->dutch, 0.0F, 30.0F, "%.1f");
    chg |= ImGui::SliderFloat("stop-motion wobble (px)", &c->boil, 0.0F, 4.0F, "%.1f");
    ImGui::PopItemWidth();
    if (ImGui::Button("defaults##cutout")) nightcutout_defaults(c), chg = true;
    ImGui::TextDisabled("the scenes' moments frozen, each from its own camera; the stage as it is, the fighters flat paper laid over it");
    ImGui::Unindent();
    ImGui::TreePop();
    if (chg) nightcutout_restart(), save_file();
}

// The terminal variations' look (nightterm.h: netstats and streak): typing speed, colours, scanlines.
void terminal_panel()
{
    NtConfig *c = nightterm_config();
    if (!ImGui::TreeNode("Night: terminal (netstats, streak)")) return;
    ImGui::Indent();
    ImGui::PushItemWidth(260.0F);
    bool chg = ImGui::SliderFloat("typing speed (characters a second)", &c->cps, 4.0F, 200.0F, "%.0f", ImGuiSliderFlags_Logarithmic);
    chg |= ImGui::SliderInt("start delay (results ticks)", &c->delay, 0, 300);
    chg |= ImGui::ColorEdit3("text colour", c->text);
    chg |= ImGui::ColorEdit3("silhouette colour", c->accent);
    chg |= ImGui::Checkbox("scanlines", &c->scanlines);
    chg |= ImGui::SliderFloat("silhouette turn (degrees a second)", &c->spin, -180.0F, 180.0F, "%.0f");
    ImGui::PopItemWidth();
    if (ImGui::Button("defaults")) nightterm_defaults(c), chg = true;
    ImGui::TextDisabled("PLAY shows: pick netstats or streak above to see them outside their conditions (netstats then has made-up numbers)");
    ImGui::Unindent();
    ImGui::TreePop();
    if (chg) save_file();
}

void variations_panel()
{
    ImGui::SeparatorText("Night: variations");
    const int forced = nightvar_forced(), def = nightvar_default();
    bool chg = false;
    // the default (nightvar.h): what every match shows when it can, the weights its fallback; saved in variations.toml
    ImGui::SetNextItemWidth(320.0F);
    if (ImGui::BeginCombo("default", def >= 0 ? nightvar_name(def) : "none: the weighted draw")) {
        if (ImGui::Selectable("none: the weighted draw", def < 0)) nightvar_set_default(-1), chg = true;
        for (int v = 0; v < NV_COUNT; v++)
            if (nightvar_built(v) && ImGui::Selectable(nightvar_name(v), def == v)) nightvar_set_default(v), chg = true;
        ImGui::EndCombo();
    }
    char rnd[200];
    snprintf(rnd, sizeof rnd, def >= 0 ? "as a match: %s, else by the weights" : "as a match: random, by the weights", def >= 0 ? nightvar_key(def) : "");
    ImGui::SetNextItemWidth(320.0F);
    if (ImGui::BeginCombo("PLAY shows", forced >= 0 ? nightvar_name(forced) : rnd)) {
        if (ImGui::Selectable(rnd, forced < 0)) nightvar_force(-1), save_file();
        for (int v = 0; v < NV_COUNT; v++) {
            ImGui::BeginDisabled(!nightvar_built(v));
            char l[160];
            snprintf(l, sizeof l, "%s%s", nightvar_name(v), nightvar_built(v) ? "" : "  (not built yet)");
            if (ImGui::Selectable(l, forced == v)) nightvar_force(v), save_file();
            ImGui::EndDisabled();
        }
        ImGui::EndCombo();
    }
    f32 odds[NV_COUNT];
    nightvar_odds(true, odds);
    static NightEntry jn[NIGHT_MAX];
    const s32 njn = nightpool_list(NIGHT_JINGLE, jn, NIGHT_MAX);
    if (ImGui::BeginTable("##nv", 4, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
        for (int v = 0; v < NV_COUNT; v++) {
            if (v == NV_VOID) {   // (the exotic ones under the main two)
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextDisabled("exotic (rare)");
            }
            NvVariation *V = nightvar_get(v);
            ImGui::PushID(v);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (nightvar_built(v) && nightvar_condition(v)[0]) ImGui::Text("%s %s", nightvar_key(v), nightvar_condition(v));
            else if (nightvar_built(v)) ImGui::TextUnformatted(nightvar_key(v));
            else ImGui::TextDisabled("%s (not built)", nightvar_key(v));
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", nightvar_name(v));
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(130.0F);
            chg |= ImGui::SliderFloat("##w", &V->weight, 0.0F, 100.0F, "weight %.0f");
            ImGui::TableNextColumn();
            if (v == def) ImGui::TextUnformatted("default");   // (every match it can show on: the odds below are the draw's, its fallback)
            else if (nightvar_built(v) && v == NV_STREAK) ImGui::TextDisabled("event");   // (outright when its condition holds, not in the draw)
            else if (nightvar_built(v)) ImGui::Text("%4.1f%%", (double)odds[v]);
            else ImGui::TextDisabled("  -");
            ImGui::TableNextColumn();
            char b[48];
            snprintf(b, sizeof b, V->njingles ? "%d jingle%s" : "any jingle", V->njingles, V->njingles == 1 ? "" : "s");
            if (ImGui::SmallButton(b)) ImGui::OpenPopup("jingles");
            if (ImGui::BeginPopup("jingles")) {
                ImGui::TextDisabled("the jingles %s may play (all ticked: any)", nightvar_key(v));
                for (s32 j = 0; j < njn; j++) {
                    bool on = nightvar_jingle_allowed(v, jn[j].name);
                    ImGui::BeginDisabled(!jn[j].on);
                    if (ImGui::Checkbox(jn[j].name, &on)) nightvar_set_jingle(v, jn[j].name, on), chg = true;
                    ImGui::EndDisabled();
                }
                const SongLib *lib = nightpool_songlib();
                if (lib && lib->nsongs) {   // (library songs: in the pool only where a list names them)
                    ImGui::SeparatorText("library songs (only when ticked)");
                    ImGui::BeginChild("##lib", ImVec2(420.0F, 180.0F), ImGuiChildFlags_Borders);
                    for (s32 j = 0; j < lib->nsongs; j++) {
                        char ref[NIGHT_NAME_MAX];
                        snprintf(ref, sizeof ref, "song:%s", lib->songs[j].id);
                        bool on = nightvar_jingle_listed(v, ref);
                        ImGui::PushID(j);
                        if (lib_song_row(&lib->songs[j], &on)) nightvar_set_jingle(v, ref, on), chg = true;
                        ImGui::PopID();
                    }
                    ImGui::EndChild();
                }
                if (V->njingles && ImGui::SmallButton("any")) V->njingles = 0, chg = true;
                if (!njn && !V->njingles) ImGui::TextDisabled("(no jingles in the pool)");
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled(def >= 0 ? "the default takes every match it can show on; the odds are the draw's for a match it can't (no hits to replay)"
                                 : "odds among the built ones (a match with no hits to replay shows the picture instead of the scenes)");
    ImGui::TextDisabled("conditions read the current room only: netstats is in the draw only in netplay (the odds above count it as if); a streak takes the screen outright, weight 0 turns it off");
    if (chg) nightvar_save();
}

// The void variation's settings (nightvoid.h): the camera, and the stage split's picker: the stage's parts as the last void frames drew them, each
// the game's own class (a far background pass: background) or forced either way, saved to data_night/victory/night/void_stages.toml. SOLO shows one part alone.
void void_panel()
{
    NvVoidConfig *c = nightvoid_config();
    bool chg = false;
    if (!ImGui::TreeNode("void: settings")) return;
    ImGui::Indent();
    static const char *const kEdge[] = { "the edge the fighters are nearer", "left", "right" };
    static const char *const kShow[] = { "the void (the background hidden)", "with the background (to compare)", "the background alone", "one part alone (picked below)" };
    ImGui::PushItemWidth(220.0F);
    chg |= ImGui::Combo("edge", &c->edge, kEdge, 3);
    chg |= ImGui::SliderFloat("yaw (toward the edge)", &c->yaw, 0.0F, 120.0F, "%.0f deg");
    chg |= ImGui::SliderFloat("tilt (+: looks up)", &c->tilt, -45.0F, 45.0F, "%.0f deg");
    chg |= ImGui::SliderFloat("in front (stage half widths)", &c->front, 0.0F, 3.0F, "%.2f");
    chg |= ImGui::SliderFloat("eye height over the fighters", &c->height, -20.0F, 80.0F, "%.0f");
    chg |= ImGui::SliderFloat("field of view", &c->fovy, 20.0F, 110.0F, "%.0f deg");
    chg |= ImGui::Combo("show", &c->show, kShow, NV_VOID_SHOWS);
    ImGui::PopItemWidth();
    if (ImGui::Button("defaults")) nightvoid_defaults(c), chg = true;
    ImGui::SeparatorText("stage split");
    static NvVoidPart parts[MODELS_SPLIT_CAT];
    const int n = nightvoid_parts(parts, MODELS_SPLIT_CAT);
    if (!nightvoid_stage()[0] || !n) {
        ImGui::TextDisabled("PLAY a night match with the void (PLAY shows: void); its stage's parts list here");
    } else {
        int nbg = 0;
        for (int i = 0; i < n; i++) nbg += parts[i].bg;
        ImGui::Text("%s: %d parts, %d background", nightvoid_stage(), n, nbg);
        ImGui::TextDisabled("auto: the game's own background pass. Click to force a part to the stage (S) or the background (B), A: back to auto,");
        ImGui::TextDisabled("\"solo\" shows it alone (the show above becomes one part alone) so you can see which mesh it is.");
        if (ImGui::BeginChild("##vparts", ImVec2(0, 260), ImGuiChildFlags_Borders)) {
            ImGuiListClipper clip;
            clip.Begin(n);
            while (clip.Step())
                for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
                    const NvVoidPart &p = parts[i];
                    ImGui::PushID((int)p.id);
                    ImGui::Text("%6u  pass %d  %-10s", (unsigned)p.id, (int)p.pass, p.forced >= 0 ? (p.bg ? "bg (forced)" : "stage (forced)") : p.bg ? "bg (auto)" : "stage (auto)");
                    ImGui::SameLine(300.0F);
                    if (ImGui::SmallButton("S")) nightvoid_force(p.id, 0), nightvoid_save();
                    ImGui::SameLine();
                    if (ImGui::SmallButton("B")) nightvoid_force(p.id, 1), nightvoid_save();
                    ImGui::SameLine();
                    if (ImGui::SmallButton("A")) nightvoid_force(p.id, -1), nightvoid_save();
                    ImGui::SameLine();
                    if (ImGui::SmallButton("solo")) c->solo = p.id, c->show = NV_VOID_SOLO, chg = true;
                    ImGui::PopID();
                }
            ImGui::EndChild();
        }
    }
    ImGui::Unindent();
    ImGui::TreePop();
    if (chg) save_file();
}

// The scenes variation's settings (nightscene.h): the scenes' timing, the camera and the stage's material. Every change shows on the next
// frame of a night victory screen; the scenes' lead and tail need the next PLAY (they're recorded by its replay).
void scenes_panel()
{
    NsConfig *c = nightscene_config();
    bool chg = false;
    if (!ImGui::TreeNode("scenes: settings")) return;
    ImGui::Indent();
    ImGui::TextDisabled("%d scene(s) kept from the last PLAY%s", (int)nightscene_ready(), nightscene_ready() ? "" : ": PLAY records them");
    static const char *const kTrack[] = { "attacker", "victim", "both" };
    static const char *const kShape[] = { "squares (parallel rays)", "half spheres (rays to their centre)", "lenses (rays from a point)" };
    static const char *const kBlend[] = { "image as the stage's colour", "image as light", "multiply" };
    ImGui::PushItemWidth(180.0F);
    chg |= ImGui::SliderInt("lead (ticks before the hit)", &c->lead, 20, 300);
    chg |= ImGui::SliderInt("tail (ticks after)", &c->tail, 10, 200);
    chg |= ImGui::SliderFloat("slow motion over the hit", &c->slowmo, 0.1F, 1.0F, "%.2fx");
    chg |= ImGui::Checkbox("each scene its own camera (low hero, high, wide, close, side on, worm's eye; the camera below is one of them)", &c->vary);
    chg |= ImGui::Combo("camera tracks", &c->track, kTrack, NS_TRACKS);
    chg |= ImGui::SliderFloat("yaw (+: round to the right)", &c->yaw, -180.0F, 180.0F, "%.0f deg");
    chg |= ImGui::SliderFloat("tilt (+: looks up)", &c->tilt, -60.0F, 60.0F, "%.0f deg");
    chg |= ImGui::SliderFloat("distance", &c->dist, 10.0F, 200.0F, "%.0f");
    chg |= ImGui::SliderFloat("field of view", &c->fovy, 15.0F, 100.0F, "%.0f deg");
    ImGui::Separator();
    static const char *const kMatName[] = { "bump (the night picture's look, into an image plane)", "projectors", "chrome (a mirror of an environment)", "brushed metal" };
    static const char *const kEnv[] = { "the pool image", "procedural studio" };
    ImGui::TextDisabled("materials the pick draws from (one per match, from the match's seed); on show now: %s", kNsMatNames[c->mat]);
    for (int mi = 0; mi < NS_MATS; mi++) {
        bool on = (c->mat_mask >> mi) & 1u;
        if (ImGui::Checkbox(kMatName[mi], &on)) c->mat_mask = on ? c->mat_mask | (1u << mi) : c->mat_mask & ~(1u << mi), chg = true;
    }
    if (!c->mat_mask) c->mat_mask = 1u << NS_MAT_CHROME, chg = true;
    chg |= ImGui::SliderFloat("strength", &c->strength, 0.0F, 1.0F, "%.2f");
    if (c->mat_mask & (1u << NS_MAT_CHROME)) {
        ImGui::TextDisabled("chrome");
        chg |= ImGui::ColorEdit3("chrome tint", c->chrome_tint, ImGuiColorEditFlags_NoInputs);
        chg |= ImGui::SliderFloat("chrome roughness", &c->chrome_rough, 0.0F, 1.0F, "%.2f");
        chg |= ImGui::SliderFloat("chrome bump warp", &c->chrome_warp, 0.0F, 3.0F, "%.2f");
        chg |= ImGui::Combo("chrome environment", &c->chrome_env, kEnv, NS_ENVS);
    }
    if (c->mat_mask & (1u << NS_MAT_BRUSHED)) {
        ImGui::TextDisabled("brushed metal");
        chg |= ImGui::ColorEdit3("brushed tint", c->brush_tint, ImGuiColorEditFlags_NoInputs);
        chg |= ImGui::SliderFloat("brushed roughness (highlight width)", &c->brush_rough, 0.0F, 1.0F, "%.2f");
        chg |= ImGui::SliderFloat("brushed grain direction", &c->brush_angle, -90.0F, 90.0F, "%.0f deg");
        chg |= ImGui::SliderFloat("brushed environment share", &c->brush_env, 0.0F, 1.0F, "%.2f");
        chg |= ImGui::Combo("brushed environment", &c->brush_env_src, kEnv, NS_ENVS);
    }
    if (c->mat_mask & ((1u << NS_MAT_BUMP) | (1u << NS_MAT_CHROME) | (1u << NS_MAT_BRUSHED))) {
        if (c->mat_mask & (1u << NS_MAT_BUMP)) {
            ImGui::TextDisabled("bump: the bump, highlights and colour are data/victory/bumper.toml's (the fighters' look)");
            chg |= ImGui::SliderFloat("plane distance (stage half widths)", &c->plane_depth, 0.0F, 8.0F, "%.2f");
            chg |= ImGui::SliderFloat("plane margin", &c->plane_margin, 0.0F, 1.0F, "%.2f");
            chg |= ImGui::SliderFloat("displacement x", &c->bump_scale, 0.0F, 4.0F, "%.2f");
            chg |= ImGui::Checkbox("the image behind (the sky)", &c->behind);
        }
        static const char *const kSoft[] = { "none (hard edges)", "bevel (creases rounded)", "frost (+ milky creases)", "feather (+ silhouette faded)",
                                             "pillow (+ rounded glass rims)" };
        chg |= ImGui::Combo("soften edges", &c->soft, kSoft, NS_SOFTS);
        if (c->soft) chg |= ImGui::SliderFloat("soften radius (px at 720p)", &c->soft_r, 1.0F, 24.0F, "%.1f");
    }
    if (!(c->mat_mask & (1u << NS_MAT_PROJ))) {
        ImGui::PopItemWidth();
        if (ImGui::Button("defaults")) {
            nightscene_defaults(c);
            chg = true;
        }
        ImGui::Unindent();
        ImGui::TreePop();
        if (chg) save_file();
        return;
    }
    chg |= ImGui::Checkbox("projectors", &c->proj);
    chg |= ImGui::Combo("shape", &c->shape, kShape, NS_SHAPES);
    chg |= ImGui::SliderInt("how many", &c->count, 1, NS_MAX_PROJ);
    chg |= ImGui::SliderFloat("arc round the front", &c->spread, 0.0F, 360.0F, "%.0f deg");
    chg |= ImGui::SliderFloat("height", &c->elev, -30.0F, 90.0F, "%.0f deg");
    chg |= ImGui::SliderFloat("distance (stage half widths)", &c->pdist, 0.5F, 8.0F, "%.2f");
    chg |= ImGui::SliderFloat("image size", &c->size, 0.1F, 3.0F, "%.2f");
    ImGui::SameLine();
    chg |= ImGui::Checkbox("tile", &c->tile);
    chg |= ImGui::Combo("blend", &c->blend, kBlend, NS_BLENDS);
    if (c->blend == NS_BLEND_ALBEDO) chg |= ImGui::SliderFloat("keep the stage's shading", &c->shade, 0.0F, 1.0F, "%.2f");
    chg |= ImGui::SliderFloat("facing sharpness", &c->facing, 0.0F, 16.0F, "%.1f");
    chg |= ImGui::SliderFloat("ray angle darkening", &c->falloff, 0.0F, 1.0F, "%.2f");
    chg |= ImGui::SliderFloat("reach (stage half widths)", &c->reach, 0.5F, 10.0F, "%.2f");
    ImGui::PopItemWidth();
    if (ImGui::Button("defaults")) {
        nightscene_defaults(c);
        chg = true;
    }
    ImGui::Unindent();
    ImGui::TreePop();
    if (chg) save_file();
}

// The night victory screen's own files (nightpool.h): the images (the picture's image layer) and the jingles, one of each picked at random
// per match from those switched on; add by path or by dropping a file on the window.
void night_panel()
{
    ImGui::SeparatorText("Night");
    bool chg = ImGui::Checkbox("narrator (Fred's lines; off by default)", &S.narrator);
    ImGui::SameLine();
    chg |= ImGui::Checkbox("one scene (the deciding KO, held)", &S.one_scene);
    if (chg) apply_play(), save_file();
    ImGui::TextDisabled("muted: the jingle alone; one scene: no cycling through the KO scenes");
    playlists_panel();
    beats_panel();
    variations_panel();
    cutout_panel();
    ant_panel();
    nearmiss_panel();
    flat_panel();
    rewind_panel();
    sphere_panel();
    shadow_panel();
    terminal_panel();
    solitaire_panel();
    void_panel();
    scenes_panel();
    ImGui::SeparatorText("Night: images and jingles");
    ImGui::TextDisabled("one of each, at random per match (the switched-on ones); drop files on the window or add a path");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 60.0F);
    const bool enter = ImGui::InputTextWithHint("##np", "/path/to/image.png or jingle.mp3", S.night_path, sizeof S.night_path, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if ((ImGui::Button("add") || enter) && S.night_path[0]) night_import(S.night_path), S.night_path[0] = 0;
    static NightEntry e[NIGHT_MAX];
    for (s32 kind = 0; kind < NIGHT_KINDS; kind++) {
        const s32 n = nightpool_list(kind, e, NIGHT_MAX);
        ImGui::Text("%s (%d)", kind == NIGHT_IMAGE ? "Images" : "Jingles", (int)n);
        if (!n) ImGui::TextDisabled(kind == NIGHT_IMAGE ? "  none: the picture's image layer stays empty" : "  none: no jingle, the narrator alone");
        for (s32 i = 0; i < n; i++) {
            ImGui::PushID(kind * 1000 + i);
            bool on = e[i].on;
            if (ImGui::Checkbox("##on", &on)) nightpool_set_on(kind, e[i].name, on);
            ImGui::SameLine();
            if (kind == NIGHT_IMAGE) {
                const VS::Thumb *t = thumb(e[i].name);
                if (t && t->img) {
                    ImGui::Image((ImTextureID)mesh_image_native(t->img), ImVec2(48.0F, 48.0F * (f32)t->h / (f32)(t->w ? t->w : 1)));
                    ImGui::SameLine();
                }
            }
            const bool armed = S.night_del[kind] == i;
            if (armed) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.6F, 0.15F, 0.15F, 1.0F));
            const bool del = ImGui::SmallButton(armed ? "sure?" : "delete");
            if (armed) ImGui::PopStyleColor();
            ImGui::SameLine();
            if (on) ImGui::TextUnformatted(e[i].name);
            else ImGui::TextDisabled("%s (off)", e[i].name);
            ImGui::PopID();
            if (del) {
                if (!armed) {
                    S.night_del[kind] = i;
                } else {
                    nightpool_remove(kind, e[i].name);
                    for (size_t k = 0; k < S.thumbs.size(); k++)   // (its preview goes too: a new file of that name is another picture)
                        if (S.thumbs[k].name == e[i].name) {
                            mesh_image_destroy(S.thumbs[k].img);
                            S.thumbs.erase(S.thumbs.begin() + (long)k);
                            break;
                        }
                    snprintf(S.status, sizeof S.status, "night %s removed: %s", nightpool_kind_name(kind), e[i].name);
                    S.night_del[kind] = -1;
                    break;
                }
            }
        }
    }
}

void controls_panel(const BumperVsStatus &st)
{
    ImGui::SeparatorText("Match");
    if (ImGui::BeginCombo("game", kGameLabel[S.game])) {
        for (int g = 0; g < MGAME_COUNT; g++) {
            if (!(content()->games & (1u << g))) continue;
            if (ImGui::Selectable(kGameLabel[g], g == S.game)) pick_game(g, false);
        }
        ImGui::EndCombo();
    }
    const SessionContent *c = content();
    if (ImGui::BeginCombo("stage", S.stage >= 0 ? c->stages[S.stage].label : "reference stage")) {
        if (ImGui::Selectable("reference stage", S.stage < 0)) S.stage = -1;
        for (int i : game_stages(S.game))
            if (ImGui::Selectable(c->stages[i].label, i == S.stage)) S.stage = i;
        ImGui::EndCombo();
    }
    ImGui::SliderInt("stocks", &S.stocks, CSS_STOCKS_MIN, CSS_STOCKS_MAX);
    ImGui::SliderInt("CPU level", &S.level, CSS_CPU_LEVEL_MIN, CSS_CPU_LEVEL_MAX);
    ImGui::Checkbox("fast: simulate a CPU-only match unseen, as fast as it runs", &S.fast);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("every port a CPU: the match runs unpaced and isn't drawn until it's decided; its ending is kept as usual (PLAY ENDING)");

    ImGui::SeparatorText("Players");
    const std::vector<int> cells = game_cells(S.game);
    for (int p = 0; p < NP; p++) {
        Port &q = S.port[p];
        ImGui::PushID(p);
        ImGui::Checkbox("##on", &q.on);
        ImGui::SameLine();
        ImGui::BeginDisabled(!q.on);
        ImGui::Text("P%d", p + 1);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(160.0F);
        if (ImGui::BeginCombo("##fighter", q.cell >= 0 ? cell_label(q.cell) : "-")) {
            for (int cell : cells)
                if (ImGui::Selectable(cell_label(cell), cell == q.cell)) q.cell = cell;
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::RadioButton("CPU", q.cpu)) q.cpu = true;
        ImGui::SameLine();
        if (ImGui::RadioButton("pad", !q.cpu)) q.cpu = false;
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    ImGui::TextDisabled("pad ports take the controllers in play in order (the first pad port the first)");

    ImGui::Spacing();
    if (ImGui::Button(st.on ? "restart match" : "start match", ImVec2(150, 0))) start_match();
    ImGui::SameLine();
    ImGui::BeginDisabled(!st.on);
    if (ImGui::Button("stop", ImVec2(80, 0)) && S.env.match.stop) S.env.match.stop(S.env.match.user), snprintf(S.status, sizeof S.status, "stopped");
    ImGui::EndDisabled();

    ImGui::SeparatorText("Victory");
    bool night = S.night;
    if (ImGui::RadioButton("day", !night)) night = false;
    ImGui::SameLine();
    if (ImGui::RadioButton("night", night)) night = true;
    if (night != S.night) {
        S.night = night;
        if (S.env.match.set_night) S.env.match.set_night(S.env.match.user, night);
        save_file();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("(day: the light transition; night: the wireframe)");
    char names[64][64];
    const s32 nb = css_bg_list(names, 64);
    static const char *const kThemeNames[] = { "default", "rainbow", "night", "sunset", "grid", "flag" };
    if (ImGui::BeginCombo("background", S.bg[0] ? S.bg : css_bg_get())) {
        for (const char *t : kThemeNames)
            if (ImGui::Selectable(t, !strcmp(S.bg, t)) && css_bg_try(t)) snprintf(S.bg, sizeof S.bg, "%s", t), save_file();
        ImGui::Separator();
        for (s32 i = 0; i < nb; i++)
            if (ImGui::Selectable(names[i], !strcmp(S.bg, names[i])) && css_bg_try(names[i])) snprintf(S.bg, sizeof S.bg, "%s", names[i]), save_file();
        ImGui::EndCombo();
    }
    ImGui::TextDisabled("the theme background the victory screen stands on");

    ImGui::SeparatorText("Play");
    bool ch = false;
    static const char *const kFrom[] = { "the last second of the match", "the transition (from the decision)", "the victory screen" };
    ImGui::TextUnformatted("PLAY starts at");
    for (int i = BUMPER_FROM_LAST_SECOND; i <= BUMPER_FROM_VICTORY; i++) {
        if (ImGui::RadioButton(kFrom[i], S.from == i)) S.from = i, ch = true;
        if (i < BUMPER_FROM_VICTORY) ImGui::SameLine();
    }
    ImGui::TextDisabled("before that the match is replayed fast from its start, silent: the screenshots are taken again by this build");
    char cur[48];
    snprintf(cur, sizeof cur, "%s", S.day_kind < 0 ? "random (the match's)" : victoryfx_kind_name(S.day_kind));
    if (ImGui::BeginCombo("day transition", cur)) {
        if (ImGui::Selectable("random (the match's)", S.day_kind < 0)) S.day_kind = -1, ch = true;
        for (int k = 0; k < (int)VTL_KINDS; k++)
            if (ImGui::Selectable(victoryfx_kind_name(k), k == S.day_kind)) S.day_kind = k, ch = true;
        ImGui::EndCombo();
    }
    snprintf(cur, sizeof cur, "%s", S.paper_anim < 0 ? "random (the match's)" : paper_anim_name(S.paper_anim));
    if (ImGui::BeginCombo("paper entrance", cur)) {
        if (ImGui::Selectable("random (the match's)", S.paper_anim < 0)) S.paper_anim = -1, ch = true;
        for (int k = 0; k < PAPER_ANIMS; k++)
            if (ImGui::Selectable(paper_anim_name(k), k == S.paper_anim)) S.paper_anim = k, ch = true;
        ImGui::EndCombo();
    }
    if (ch) apply_play(), save_file();
    ImGui::TextDisabled("the day transition's pieces leaving the frozen frame (night: always the wireframe)");
    ImGui::TextDisabled("and how the picture's paper comes onto the victory screen; random: what the match deals");
    ImGui::Spacing();
    if (ImGui::Button("silhouette lab...")) silab_open(S.env.models, S.env.content);
    ImGui::SameLine();
    ImGui::TextDisabled(" ");
    night_panel();
    ImGui::SameLine();
    ImGui::TextDisabled("rates random poses' silhouettes (an experiment for choosing the screenshots)");
}

void ending_panel(const BumperVsStatus &st)
{
    ImGui::BeginDisabled(!st.clip);
    if (ImGui::Button("PLAY ENDING", ImVec2(200, 44)) && S.env.match.ending) {
        if (!S.env.match.ending(S.env.match.user, true)) snprintf(S.status, sizeof S.status, "no ending to play");
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!st.clip || !S.env.match.save);
    if (ImGui::Button("SAVE", ImVec2(90, 44))) {
        char path[1024];
        if (S.env.match.save(S.env.match.user, path, sizeof path)) {
            const char *b = strrchr(path, '/');
            snprintf(S.status, sizeof S.status, "saved %s", b ? b + 1 : path);
        } else {
            snprintf(S.status, sizeof S.status, "couldn't save (no cache folder?)");
        }
        scan_saved();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginGroup();
    if (st.pending) ImGui::TextUnformatted("loading the saved match: it plays when ready...");
    else if (!st.on) ImGui::TextUnformatted("no match: pick the fighters and start one");
    else if (st.clip)
        ImGui::Text("match kept: P%d wins (%.1f s to the victory screen). %s", st.winner + 1, (double)st.clip_ticks / 60.0, st.night ? "Night." : "Day.");
    else if (st.simulating) ImGui::Text("simulating the match fast: %.1f s of it so far...", (double)st.clip_ticks / 60.0);
    else if (st.recording) ImGui::Text("keeping the match (%.1f s so far)...", (double)st.clip_ticks / 60.0);
    else ImGui::Text("%s, tick %llu: the ending is kept when someone wins", st.phase >= 0 && st.phase < 5 ? kPhase[st.phase] : "?", (unsigned long long)st.tick);
    ImGui::TextDisabled("%s", S.status);
    ImGui::EndGroup();

    ImGui::SeparatorText("Saved matches");
    if (S.saved.empty()) ImGui::TextDisabled("none yet: SAVE keeps the ending above (%s)", saved_dir().c_str());
    if (ImGui::BeginChild("saved", ImVec2(0, 0))) {
        for (int i = 0; i < (int)S.saved.size(); i++) {
            const Saved &sv = S.saved[(size_t)i];
            ImGui::PushID(i);
            ImGui::BeginDisabled(!sv.playable || st.pending);
            if (ImGui::Button("play")) {
                char err[200] = "";
                if (S.env.match.play_file && S.env.match.play_file(S.env.match.user, sv.path.c_str(), err, sizeof err))
                    snprintf(S.status, sizeof S.status, "loading %s", sv.h.label);
                else
                    snprintf(S.status, sizeof S.status, "can't play it: %s", err);
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            const bool armed = S.del_armed == i;
            if (armed) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.6F, 0.15F, 0.15F, 1.0F));
            const bool del = ImGui::Button(armed ? "sure?" : "delete");
            if (armed) ImGui::PopStyleColor();
            ImGui::SameLine();
            ImGui::Text("%s  %s%s", sv.h.when, sv.h.label, sv.h.night ? "  (saved at night)" : "");
            if (!sv.playable) ImGui::SameLine(), ImGui::TextDisabled("(another build's: can't play)");
            ImGui::PopID();
            if (del) {
                if (!armed) {
                    S.del_armed = i;
                } else {
                    SDL_RemovePath(sv.path.c_str());
                    snprintf(S.status, sizeof S.status, "deleted %s", sv.h.label);
                    scan_saved();
                    break;
                }
            }
        }
    }
    ImGui::EndChild();
}

}   // namespace

extern "C" void bumperstudio_open(const BumperStudioEnv *env, const char *game)
{
    S = VS();
    S.env = *env;
    S.open = true;
    S.file = std::string(env->data_dir ? env->data_dir : "data") + "/victory/victory_studio.toml";
    for (int p = 0; p < NP; p++) S.port[p].on = p < 2, S.port[p].cpu = true;
    pick_game(S.game, false);
    load_file();
    scan_saved();
    if (game && *game)
        for (int g = 0; g < MGAME_COUNT; g++)
            if (!strcmp(game, kManifestGameKeys[g])) pick_game(g, false);
    if (S.bg[0]) css_bg_try(S.bg);
    apply_play();
    if (const char *e = getenv("SM_VS_AUTO")) S.auto_frames = atoi(e) > 0 ? atoi(e) : 90;
    if (const char *e = getenv("SM_VS_NIGHT")) S.night = atoi(e) != 0;
    if (S.env.match.set_night) S.env.match.set_night(S.env.match.user, S.night);   // (the saved day / night from the start: PLAY of a saved ending reads it)
    if (const char *e = getenv("SM_VS_DAYKIND")) S.day_kind = atoi(e), apply_play();
    if (const char *e = getenv("SM_VS_PAPER")) S.paper_anim = atoi(e), apply_play();
    if (const char *e = getenv("SM_VS_FROM")) S.from = atoi(e), apply_play();
    if (const char *e = getenv("SM_VS_SCENES")) nightvar_force(atoi(e) != 0 ? NV_SCENES : NV_PICTURE);   // dev: the scenes every PLAY (0: the picture)
    if (const char *e = getenv("SM_VS_VARIATION")) {   // dev: a variation's key every PLAY, or "random"
        nightvar_force(-1);
        for (int v = 0; v < NV_COUNT; v++)
            if (!strcmp(e, nightvar_key(v))) nightvar_force(v);
    }
    if (const char *e = getenv("SM_VS_SCENE_SET")) {   // dev: "key=value,...", the file's keys (sc_yaw=30,pj_shape=1)
        std::string list = e;
        for (size_t at = 0; at <= list.size();) {
            const size_t cm = list.find(',', at), eq = list.find('=', at);
            if (eq != std::string::npos && (cm == std::string::npos || eq < cm)) {
                const std::string k = list.substr(at, eq - at), v = list.substr(eq + 1, cm == std::string::npos ? std::string::npos : cm - eq - 1);
                scene_key(k.c_str(), v.c_str(), v == "true" || v == "1");
            }
            if (cm == std::string::npos) break;
            at = cm + 1;
        }
    }
    if (const char *e = getenv("SM_VS_NIGHT_IMPORT")) {   // dev: "a.png,b.mp3": into the night pool, as a drop would
        std::string list = e;
        for (size_t at = 0; at <= list.size();) {
            const size_t c = list.find(',', at);
            const std::string one = list.substr(at, c == std::string::npos ? std::string::npos : c - at);
            if (!one.empty()) night_import(one.c_str()), SDL_Log("victory studio: %s", S.status);
            if (c == std::string::npos) break;
            at = c + 1;
        }
    }
}

extern "C" bool bumperstudio_is_open(void) { return S.open; }
extern "C" void bumperstudio_drop(const char *path)
{
    if (S.open && path) night_import(path);   // (a dropped file: into the night pool, by its kind)
}
extern "C" bool bumperstudio_busy(void) { return S.open && (S.frame < 6u || (S.auto_frames > 0 && S.auto_res < S.auto_frames)); }
extern "C" void bumperstudio_pre_frame(void) {}

extern "C" void bumperstudio_shutdown(void)
{
    if (!S.open) return;
    for (VS::Thumb &t : S.thumbs) mesh_image_destroy(t.img);
    S.thumbs.clear();
    if (S.env.match.stop) S.env.match.stop(S.env.match.user);
    victoryfx_force_kind(-1), paper_anim_force(-1), app_audio_night_narration_reset(), results_night_single(false), results_night_scenes(false);
    nightvar_force(-1), nightscene_plan(NULL, 0);
    S.open = false;
}

extern "C" void bumperstudio_frame(void)
{
    if (!S.open) return;
    S.frame++;
    ImGuiIO &io = ImGui::GetIO();
    const BumperVsStatus st = status();
    if (S.auto_frames > 0) {   // dev ($SM_VS_AUTO): the whole flow unattended
        if (!S.auto_started && S.frame >= 3) {
            S.auto_started = true;
            for (int p = 0; p < NP; p++) S.port[p].cpu = true;
            S.level = CSS_CPU_LEVEL_MAX, S.stocks = 1;
            char err[200] = "";
            if (const char *e = getenv("SM_VS_PLAY_FILE")) {   // (dev: a saved ending from disk instead of a new match)
                if (!S.env.match.play_file(S.env.match.user, e, err, sizeof err)) SDL_Log("victory studio: %s: %s", e, err);
            } else start_match();
        }
        if (st.clip && !st.ending && !S.auto_played && getenv("SM_VS_AUTOSAVE")) {   // ($SM_VS_AUTOSAVE: through the file: save, then play it from disk)
            char path[1024], err[200] = "";
            S.auto_played = S.env.match.save(S.env.match.user, path, sizeof path) && S.env.match.play_file(S.env.match.user, path, err, sizeof err);
            if (!S.auto_played) SDL_Log("victory studio: the saved round trip failed: %s", err);
            scan_saved();
        }
        if (st.clip && !st.ending && !S.auto_played) S.auto_played = S.env.match.ending(S.env.match.user, true);
        if (st.ending && st.phase == SESSION_RESULTS) S.auto_res++;
    }
    if (st.ending) {   // the ending full window: only the way back
        if (S.env.match.set_rect) S.env.match.set_rect(S.env.match.user, 0, 0, 0, 0);
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5F, 8.0F), ImGuiCond_Always, ImVec2(0.5F, 0));   // (top centre: the HUD's hints hold the corners)
        ImGui::SetNextWindowBgAlpha(0.55F);
        if (ImGui::Begin("##vs_back", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav)) {
            if (st.replaying) ImGui::Text("%s: %.1f s to go", st.choosing ? "choosing the screenshots" : "replaying the match", (double)st.replay_left / 60.0);
            else ImGui::TextDisabled("%s · %s", st.phase >= 0 && st.phase < 5 ? kPhase[st.phase] : "?", st.night ? "night" : "day");
            ImGui::SameLine();
            if (ImGui::Button("replay")) S.env.match.ending(S.env.match.user, true);
            ImGui::SameLine();
            if (ImGui::Button("back (Esc)")) S.env.match.ending(S.env.match.user, false);
        }
        ImGui::End();
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) S.env.match.ending(S.env.match.user, false);
        return;
    }
    const f32 panel_w = 470.0F;
    f32 mw, mh;
    match_area(io, panel_w, &mw, &mh);
    set_rect(io, mw, mh);
    // the match's area: framed; a note while nothing shows there (no match yet, or the session waiting between endings)
    ImDrawList *bg = ImGui::GetBackgroundDrawList();
    bg->AddRect(ImVec2(0, 0), ImVec2(mw, mh), IM_COL32(90, 90, 110, 255));
    if (!st.on || st.phase != SESSION_MATCH || st.simulating) {
        char sim[96];
        snprintf(sim, sizeof sim, "simulating the match fast: %.1f s of it so far", (double)st.clip_ticks / 60.0);
        const char *t = !st.on ? "the match plays here" : st.simulating ? sim : st.clip ? "match over: its ending is kept (PLAY ENDING)" : st.phase == SESSION_LOADING ? "loading..." : "";
        const ImVec2 ts = ImGui::CalcTextSize(t);
        bg->AddText(ImVec2((mw - ts.x) * 0.5F, (mh - ts.y) * 0.5F), IM_COL32(170, 170, 190, 255), t);
    }
    const ImGuiWindowFlags wf = ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove;
    ImGui::SetNextWindowPos(ImVec2(mw, 0));
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x - mw, io.DisplaySize.y));
    if (ImGui::Begin("Victory studio", nullptr, wf)) {
        ImGui::TextUnformatted("VICTORY STUDIO");
        controls_panel(st);
    }
    ImGui::End();
    ImGui::SetNextWindowPos(ImVec2(0, mh));
    ImGui::SetNextWindowSize(ImVec2(mw, io.DisplaySize.y - mh));
    if (ImGui::Begin("##vs_ending", nullptr, wf)) ending_panel(st);
    ImGui::End();
}
#else
extern "C" void bumperstudio_open(const BumperStudioEnv *, const char *) {}
extern "C" bool bumperstudio_is_open(void) { return false; }
extern "C" void bumperstudio_drop(const char *) {}
extern "C" bool bumperstudio_busy(void) { return false; }
extern "C" void bumperstudio_pre_frame(void) {}
extern "C" void bumperstudio_shutdown(void) {}
extern "C" void bumperstudio_frame(void) {}
#endif
