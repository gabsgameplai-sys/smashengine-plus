// skinprop.inc — the prop studio (the skin studio's "props" tab; FRONTEND.md "The prop studio"), included by skinstudio.cpp inside
// its anonymous namespace after skineyeline.inc and skinsuit.inc (it works on the studio's state S, the eyeline tab's EU and the suit
// tab's SU). One correction loop for the three room-theme props that sit on each fighter's own model:
//   glasses  the glasses (MLG, DOWNWARD SPIRAL: [[props]] kind = "sunglasses"; WEEB TRASH: kind = "glasses", the round ones) at the
//            eyeline anchor, data/anchors/<game>.toml; one anchor for both styles, the style picked in the panel;
//   shirt    the WEEB TRASH decal tee (kind = "shirt", mode = "decal"): its box on the bind pose (data/suits/decal_boxes.toml), its side,
//            "no decal", the joints kept out of the projection, and the picture's face box (faces_fix.toml beside faces.toml);
//   suit     the DOWNWARD SPIRAL suit (kind = "suit", set = "business"): the fighter's entry in data/suits/<game>.toml (the regions per
//            joint, the hidden and bare draws, the cuts, the skirt, the shell, the details' frames), the set in sets.toml and its
//            [tuning] (both global).
// The view draws the fighter as a match does: the costume's props built by suitdraw (suitdraw_build_own, the match's own build) and drawn
// with suitdraw_body_begin / suitdraw_after; the edits go into that build (suitdraw_glasses_set, suitdraw_edit_box, suitdraw_decal_refit),
// nothing studio-only. Left: the theme, the game's tab, every fighter's costumes with thumbnails and marks (corrected, missing, flagged);
// centre: the view (orbit, the front / side / back snaps, a pose scrub) with the glasses' gizmo or the boxes over it; right: the knobs.
// Keys: J / K next / previous costume (shift: fighters), N next flagged, X flag, B the A/B (hold: the saved while held; tap: toggle),
// ctrl+Z / ctrl+shift+Z undo / redo, ctrl+S save, 1 2 3 front / side / back, T the bind pose, W the wait, arrows / page up, down nudge the
// glasses. Headless scripting for captures and the test ($SM_PROP_EDIT, $SM_PROP_VIEW, $SM_PROP_POSE, $SM_PROP_LIST):
// FRONTEND.md "The prop studio". Presentation tooling only: nothing here reaches the sim, a session or netplay.

// --- state -------------------------------------------------------------------------------------------------------------

enum { PROP_GLASSES, PROP_SHIRT, PROP_SUIT, PROP_THEMES };
enum { PP_T, PP_WAIT, PP_RUN, PP_SMASH, PP_WIN, PP_OTHER };
enum { SNAP_FREE, SNAP_FRONT, SNAP_SIDE, SNAP_BACK, SNAP_YAW };

struct PropShirt {
    DecalBox box;
    f32 face[4];                   // the picture's face box (x, y, w, h of the picture; w 0: none, the portrait's head)
};

struct PropSuit {
    SuitEntry e;                   // the costume's entry as used (suitfile_resolve: its own block, else the fighter's)
    bool own;                      // written into the costume's own block (costume 1 and up)
};
struct PropSuitUndo { PropSuit su; SuitSet set; SuitTuning tune; };

struct PropCostume { char label[64]; s32 slot; };
struct PropFighter { std::vector<PropCostume> cos; bool listed; };

struct PropUi {
    bool inited;
    s32 theme;                     // PROP_GLASSES, PROP_SHIRT
    s32 props_theme;               // the props suitdraw is set for (-1 none)
    u8 wide;                       // the shirt theme's wide rule (theme.toml `wide`, hundredths)
    bool wide_view;                // the poses drawn stretched as the theme's match draws them (never the bind pose: the boxes are unstretched)
    char art_dir[700];             // the shirt's pictures
    char key[160];                 // the costume set up (theme, game, fighter, slot)
    bool setup;
    SuitDrawn *sd, *sd_saved;      // the edited build, the saved one (the shirt's A/B)
    bool want_build;
    f64 build_at;                  // (a box drag's rebuild: a moment after the last change)
    char build_log[320];
    // glasses
    EyeAnchor ga_saved;
    s32 setup_cos;                 // S.cur_cos when this costume was set up (the auto-save on leaving it)
    bool gdirty;                   // a change outside the anchor (its own block or not, copied to every costume): to save
    std::vector<EyeAnchor> gundo;
    s32 gucur;
    bool gizmo;                    // dragging the glasses
    int modal;                     // Blender-style: 1 G (move with the mouse), 2 R (rotate about the view / an axis), 3 S (scale); 0 none
    int modal_axis;                // X / Y / Z pressed during it: the anchor's axis it keeps to (-1: free)
    EyeAnchor modal_from;          // the anchor before it (right click / Esc puts it back)
    f32 modal_ang;                 // R: the mouse's last angle around the glasses on screen
    f32 modal_d0;                  // S: the mouse's distance from the glasses on screen when it began
    s32 gstyle;                    // the style drawn (eyeline.h EYE_GLASSES_*: the panel's picker, $SM_PROP_GLASSES_STYLE, `style=` in $SM_PROP_EDIT)
    s32 reslot_pick;
    // shirt
    DecalBoxFile *dbf;
    char dbf_game[16];
    PropShirt sh, sh_saved;
    f32 face_det[4];               // the detector's face box (faces.toml), for "the detector's"
    bool sh_block;                 // the file has a block for the fighter
    std::vector<PropShirt> sundo;
    s32 sucur;
    const WeebArt *wa;
    MeshImage *pic;
    s32 pic_w, pic_h;
    char pic_path[600];
    bool bind_ok;
    f32 anchor[3];                 // the root joint at the bind pose (the boxes' origin)
    char anchor_name[32];
    V3 bmin, bmax;                 // the body at the bind pose
    s32 bdrag;                     // a box drag: -1 none, 0..3 corners, 4..7 edges, 8 move, 9 new
    s32 bdrag_side;
    f32 bdrag_box[4];
    V3 bdrag_p0;
    s32 fdrag;                     // a face box drag on the picture: as bdrag
    ImVec2 fdrag_m0;
    f32 fdrag_face[4];
    // suit
    PropSuit su, su_saved;
    bool su_file;                  // the entry came from the file (else made now, as the batch would)
    char su_note[160];
    std::vector<PropSuitUndo> xundo;
    s32 xucur;
    SuitText *st;                  // the game's <game>.toml as text (copy to all costumes' blocks until the save)
    char st_game[16];
    bool st_dirty;
    SuitSets xsets;                // sets.toml as read (the list; [tuning])
    bool xsets_loaded;
    SuitSet xset, xset_saved;      // the set previewed: as edited, as in the file
    SuitTuning xtune, xtune_saved; // [tuning]: as edited, as in the file
    char props_set[32];            // the set suitdraw is set for
    std::vector<std::string> details;
    bool want_regions, colorize;
    std::vector<u32> jverts, jsub; // each joint's vertices, and with those under it
    std::vector<s32> jdepth;
    char jfilter[64];
    V3 smin, smax;                 // the body at the wait pose (the cut planes' extent)
    s32 cdrag;                     // a cut plane dragged: 0 above, 1 below, -1 none
    f32 cdrag_v;
    ImVec2 cdrag_m;
    s32 xdrag;                     // a detail frame dragged (its slot), -1 none
    ImVec2 xdrag_m;
    f32 xdrag_tw[3], xdrag_scale;
    V3 xdrag_dw;
    SuitDecalFrame frames[SUIT_DECALS];
    bool have_frames;
    f32 ref_floor, ref_h;
    std::map<std::string, s8> bakes;   // "game/fighter/slot": the regions bake is in the cache (the list's marks)
    // view
    s32 pose, pose_motion, pose_last, pose_last_m;
    s32 snap;
    f32 snap_yaw, snap_pitch;      // SNAP_YAW ($SM_PROP_VIEW yaw:DEG[,PITCH[,head]]): the model's frame, 0 its +z, 90 its +x
    bool snap_head;                // (,head: framed on the glasses' anchor, the head close)
    bool ab;                       // the saved shown
    s32 ab_down;
    f64 ab_t;
    // the list
    s32 filter;                    // 0 all, 1 to do, 2 flagged, 3 corrected
    std::map<std::string, PropFighter> roster;   // "game/fighter": its costumes
    std::set<std::string> flags;   // "theme game fighter cNN"
    bool flags_loaded;
    std::map<std::string, MeshImage *> thumbs;
    std::set<std::string> thumb_none;
    MeshTarget *tt;
    s32 thumb_wait;
    bool scroll_to, need_frame;
    char msg[320];
    // the scripted run ($SM_PROP_EDIT)
    bool script_done, script_ab;
};

PropUi PU;

const char *const kPropTheme[PROP_THEMES] = { "glasses", "shirt", "suit" };
const u32 kThumb = 96;

void prop_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void prop_log(const char *fmt, ...)
{
    char b[768];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    SDL_Log("propstudio: %s", b);
}

// (the suit's, below)
void prop_suit_sets_load(bool again);
void prop_suit_setup();
void prop_suit_build(bool both);
bool prop_suit_dirty();
bool prop_suit_same(const PropSuit &a, const PropSuit &b);
bool prop_suit_set_same(const SuitSet &a, const SuitSet &b);
void prop_suit_changed(bool regions);
void prop_suit_save();
void prop_suit_panel(f32 w);
void prop_suit_script(const std::string &k, const std::string &v);
void prop_undo_push();
void prop_build(bool both);
void prop_ensure_bake(bool force);
struct Cam;
bool prop_proj(const Cam &c, ImVec2 p0, ImVec2 size, V3 p, ImVec2 *o);

// --- files ---------------------------------------------------------------------------------------------------------------

// <cache>/propstudio (the flags, the thumbnails); "" without a cache.
const char *prop_cache_dir()
{
    static char d[800];
    const char *root = sm_cache_enabled() ? sm_cache_root() : NULL;
    if (!root || !root[0]) return "";
    snprintf(d, sizeof d, "%s/propstudio", root);
    mkdir(d, 0755);
    return d;
}

void prop_mkdirs(const char *path)
{
    char p[900];
    snprintf(p, sizeof p, "%s", path);
    for (char *s = p + 1; *s; s++)
        if (*s == '/') *s = 0, mkdir(p, 0755), *s = '/';
}

void prop_flags_load()
{
    PU.flags_loaded = true;
    PU.flags.clear();
    char p[900];
    snprintf(p, sizeof p, "%s/flags.txt", prop_cache_dir());
    FILE *f = prop_cache_dir()[0] ? fopen(p, "r") : NULL;
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        size_t l = strlen(line);
        while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = 0;
        if (l && line[0] != '#') PU.flags.insert(line);
    }
    fclose(f);
}

void prop_flags_save()
{
    if (!prop_cache_dir()[0]) return;
    char p[900];
    snprintf(p, sizeof p, "%s/flags.txt", prop_cache_dir());
    std::string t = "# the prop studio's \"looks wrong\" flags: theme game fighter costume\n";
    for (const std::string &k : PU.flags) t += k + "\n";
    char err[256];
    write_text(p, t.c_str(), err, sizeof err);
}

std::string prop_flag_key(const char *game, const char *fighter, const char *cos)
{
    return std::string(kPropTheme[PU.theme]) + " " + game + " " + fighter + " " + cos;
}

const char *prop_suits_dir() { return suit_dir(); }

void prop_dbf_open()
{
    if (PU.dbf && !strcmp(PU.dbf_game, "all")) return;
    decalbox_free(PU.dbf);
    char p[900];
    snprintf(p, sizeof p, "%s/decal_boxes.toml", prop_suits_dir());
    PU.dbf = decalbox_load(p);
    snprintf(PU.dbf_game, sizeof PU.dbf_game, "all");
}

// The picture's path relative to the pictures' folder (faces.toml's key).
bool prop_rel(const WeebArt *a, char *out, size_t n)
{
    const char *d = weebart_dir();
    const size_t dl = strlen(d);
    if (!a || !dl || strncmp(a->image, d, dl) || a->image[dl] != '/') return false;
    snprintf(out, n, "%s", a->image + dl + 1);
    return true;
}

// The detector's face box for a picture (faces.toml as weebart reads it), the centre when it has none.
void prop_face_det(const WeebArt *a, f32 out[4])
{
    out[0] = out[1] = 0.5F, out[2] = out[3] = 0.0F;
    char p[900];
    snprintf(p, sizeof p, "%s/faces.toml", weebart_dir());
    char *t = read_text(p);
    if (!t || !a) return free(t);
    WeebArt one = *a;
    one.face[0] = one.face[1] = 0.5F, one.face[2] = one.face[3] = 0.0F;
    weebart_parse_faces(t, &one, 1);
    memcpy(out, one.face, sizeof one.face);
    free(t);
}

// faces_fix.toml beside faces.toml: the picture's line set (or taken out when the face is the detector's).
bool prop_face_save(const WeebArt *a, const f32 face[4], const f32 det[4])
{
    char rel[600];
    if (!prop_rel(a, rel, sizeof rel)) return false;
    char p[900];
    snprintf(p, sizeof p, "%s/faces_fix.toml", weebart_dir());
    char *t = read_text(p);
    std::string out, want = std::string("\"") + rel + "\"";
    bool same = true;
    for (int k = 0; k < 4; k++) same &= fabsf(face[k] - det[k]) < 1e-4F;
    char line[700];
    snprintf(line, sizeof line, "%s = [%.4f, %.4f, %.4f, %.4f]", want.c_str(), (double)face[0], (double)face[1], (double)face[2], (double)face[3]);
    bool put = false;
    if (!t || !t[0])
        out = "# The prop studio's face boxes (FRONTEND.md \"The prop studio\"): read after faces.toml and over it, so a re-run of\n"
              "# tools/themes/weeb_faces.py keeps them. \"picture\" = [x, y, w, h], fractions of the picture; [0.5, 0.5, 0, 0]: no face.\n";
    for (const char *q = t ? t : ""; *q;) {
        const char *e = strchr(q, '\n');
        std::string l(q, e ? (size_t)(e - q) : strlen(q));
        q = e ? e + 1 : q + strlen(q);
        if (!l.compare(0, want.size(), want)) {
            if (!same && !put) out += std::string(line) + "\n";
            put = true;
            continue;
        }
        out += l + "\n";
    }
    if (!put && !same) out += std::string(line) + "\n";
    free(t);
    char err[256];
    return write_text(p, out.c_str(), err, sizeof err);
}

// --- the costumes' list -----------------------------------------------------------------------------------------------------

PropFighter &prop_fighter(const char *name)
{
    PropFighter &pf = PU.roster[std::string(S.be->game) + "/" + name];
    if (!pf.listed) {
        pf.listed = true;
        StudioCostume cos[MAX_COSTUMES];
        const s32 n = S.be->costumes(name, cos, MAX_COSTUMES);
        for (s32 i = 0; i < n; i++) {
            PropCostume c;
            snprintf(c.label, sizeof c.label, "%s", cos[i].label);
            c.slot = cos[i].slot;
            pf.cos.push_back(c);
        }
    }
    return pf;
}

// A costume's mark: 0 nothing to do (auto, the rule), 1 corrected, 2 missing (no anchor / no picture / no face), 3 no decal.
s32 prop_status(const char *fighter, s32 ci, const char *label, char *why, size_t n)
{
    why[0] = 0;
    if (PU.theme == PROP_GLASSES) {
        eye_open_file();
        char key[16];
        eye_costume_key(label, key, sizeof key);
        EyeAnchor a;
        bool own = false;
        const char *fn = fighter;
        if (!strcmp(fn, "nana") && !eyefile_get(EU.file, "nana", NULL)) fn = "popo";
        if (!eyefile_resolve(EU.file, fn, ci > 0 ? key : NULL, &a, &own)) return snprintf(why, n, "no anchor"), 2;
        if (!strcmp(a.how, "none")) return snprintf(why, n, "no anchor (a guess)"), 2;
        if (!strcmp(a.how, "manual") || eye_anchor_tweaked(&a)) return snprintf(why, n, "corrected%s", own ? " (own)" : ""), 1;
        return snprintf(why, n, "auto, drift %.3f", (double)a.drift), 0;
    }
    if (PU.theme == PROP_SUIT) {
        suit_open_file();
        char key[16];
        eye_costume_key(label, key, sizeof key);
        SuitEntry e;
        bool own = false;
        if (!suitfile_resolve(SU.file, fighter, ci > 0 ? key : NULL, &e, &own)) return snprintf(why, n, "no entry in %s.toml (no suit)", S.be->game), 2;
        if (!strcmp(e.body, "none")) return snprintf(why, n, "no suit (body = none)"), 3;
        const PropFighter &pf = prop_fighter(fighter);
        const s32 slot = ci >= 0 && ci < (s32)pf.cos.size() ? pf.cos[(size_t)ci].slot : 0;
        char bk[96];
        snprintf(bk, sizeof bk, "%s/%s/%d", S.be->game, fighter, (int)slot);
        auto it = PU.bakes.find(bk);
        if (it == PU.bakes.end()) {
            char p[900];
            struct stat st;
            it = PU.bakes.emplace(bk, (s8)(suitdraw_bake_path(p, sizeof p, S.be->game, fighter, slot, false) && stat(p, &st) == 0)).first;
        }
        if (!it->second) return snprintf(why, n, "no regions bake (a match draws none)"), 2;
        bool tw = !strcmp(e.how, "manual") || e.nbare;   // (the suit's own tweaks: the tee's keys are the shirt's)
        for (int s = 0; s < SUIT_DECALS; s++) tw |= e.decal[s][2] != 0.0F;
        if (tw) return snprintf(why, n, "corrected (%s%s)", e.how, own ? ", own block" : ""), 1;
        return snprintf(why, n, "auto, %s%s", e.body, e.skirt ? ", skirt" : ""), 0;
    }
    prop_dbf_open();
    DecalBox b;
    const bool blk = decalbox_get(PU.dbf, S.be->game, fighter, &b);
    const WeebArt *wa = weebart_find_kind(S.be->game, fighter, ci);
    if (blk && b.skip) return snprintf(why, n, "no decal"), 3;
    if (!wa) return snprintf(why, n, "no picture"), 2;
    if (!(blk && (b.has[0] || b.has[1]))) return snprintf(why, n, "no box (the rule's place)"), 2;
    if (wa->face[2] <= 0.0F) return snprintf(why, n, "box, no face"), 2;
    return snprintf(why, n, "box%s", wa->face_src == 2 ? ", face fixed" : ""), 1;
}

std::string prop_thumb_key(const char *game, const char *fighter, const char *label)
{
    char k[16];
    eye_costume_key(label, k, sizeof k);
    const bool round = PU.theme == PROP_GLASSES && PU.gstyle == EYE_GLASSES_ROUND;   // (the round glasses' thumbnails apart)
    return std::string(kPropTheme[PU.theme]) + (round ? "_round/" : "/") + game + "/" + fighter + "." + k;
}

MeshImage *prop_thumb(const std::string &key)
{
    auto it = PU.thumbs.find(key);
    if (it != PU.thumbs.end()) return it->second;
    if (PU.thumb_none.count(key) || !prop_cache_dir()[0]) return NULL;
    char p[900];
    snprintf(p, sizeof p, "%s/thumbs/%s.png", prop_cache_dir(), key.c_str());
    int w, h, ch;
    u8 *px = stbi_load(p, &w, &h, &ch, 4);
    if (!px) {
        PU.thumb_none.insert(key);
        return NULL;
    }
    RmImage im = { (u16)w, (u16)h, px };
    MeshImage *mi = mesh_image_upload(&im, true, false);
    stbi_image_free(px);
    PU.thumbs[key] = mi;
    return mi;
}

void prop_select(s32 fi, s32 ci)
{
    if (fi < 0 || fi >= S.nf) return;
    if (fi != S.cur) select_fighter(fi, ci);
    else if (ci != S.cur_cos && ci >= 0 && ci < S.ncos) S.cur_cos = ci, request_load(S.names[fi], &S.cos[ci], false);
    PU.scroll_to = true;
}

bool prop_shown(const char *fighter, s32 ci, const char *label)
{
    if (!PU.filter) return true;
    char why[96];
    const s32 st = prop_status(fighter, ci, label, why, sizeof why);
    const bool flag = PU.flags.count(prop_flag_key(S.be->game, fighter, label)) != 0;
    if (PU.filter == 1) return st == 2 || flag;
    if (PU.filter == 2) return flag;
    return st == 1;
}

// The next (dir 1) or previous costume in the list's order (fighters: whole fighters; flagged: the next flagged).
void prop_step(s32 dir, bool fighters, bool flagged)
{
    if (!S.nf || S.cur < 0) return;
    s32 f = S.cur, c = S.cur_cos;
    for (s32 guard = 0; guard < 4096; guard++) {
        if (fighters) {
            f = (f + dir + S.nf) % S.nf;
            c = 0;
        } else {
            c += dir;
            const s32 nc = (s32)prop_fighter(S.names[f]).cos.size();
            if (c < 0 || c >= nc) {
                f = (f + dir + S.nf) % S.nf;
                c = dir > 0 ? 0 : (s32)prop_fighter(S.names[f]).cos.size() - 1;
            }
        }
        const PropFighter &pf = prop_fighter(S.names[f]);
        if (c < 0 || c >= (s32)pf.cos.size()) continue;
        const char *lb = pf.cos[(size_t)c].label;
        if (flagged ? PU.flags.count(prop_flag_key(S.be->game, S.names[f], lb)) != 0 : prop_shown(S.names[f], c, lb)) {
            prop_select(f, c);
            return;
        }
        if (f == S.cur && c == S.cur_cos) return;
    }
}

void prop_list_panel(f32 h)
{
    ImGui::BeginChild("proplist", ImVec2(0, h), ImGuiChildFlags_Borders);
    // the theme
    ImGui::TextDisabled("prop");
    ImGui::SameLine();
    s32 th = PU.theme;
    if (ImGui::RadioButton("glasses", th == PROP_GLASSES)) th = PROP_GLASSES;
    ImGui::SameLine();
    if (ImGui::RadioButton("WEEB shirt", th == PROP_SHIRT)) th = PROP_SHIRT;
    ImGui::SameLine();
    if (ImGui::RadioButton("suit", th == PROP_SUIT)) th = PROP_SUIT;
    if (th != PU.theme) {
        PU.theme = th;
        PU.setup = false;
    }
    // the game: a tab each
    const StudioBackend *bes[8];
    const s32 nb = studio_backends(bes, 8);
    if (ImGui::BeginTabBar("propgames")) {
        for (s32 i = 0; i < nb; i++) {
            if (!bes[i]->available()) continue;
            const bool cur = bes[i] == S.be;
            if (ImGui::BeginTabItem(bes[i]->label, NULL, cur && PU.scroll_to ? ImGuiTabItemFlags_SetSelected : 0)) {
                if (!cur && !S.job) switch_game(bes[i], NULL, 0), PU.setup = false;
                ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();
    }
    ImGui::SetNextItemWidth(-1);
    const char *kFilter[4] = { "every costume", "to do (missing or flagged)", "flagged", "corrected" };
    ImGui::Combo("##filter", &PU.filter, kFilter, 4);
    // a count of the marks
    s32 cnt[4] = { 0, 0, 0, 0 }, nflag = 0;
    for (s32 i = 0; i < S.nf; i++) {
        const PropFighter &pf = prop_fighter(S.names[i]);
        for (size_t c = 0; c < pf.cos.size(); c++) {
            char why[96];
            cnt[prop_status(S.names[i], (s32)c, pf.cos[c].label, why, sizeof why)]++;
            nflag += PU.flags.count(prop_flag_key(S.be->game, S.names[i], pf.cos[c].label)) != 0;
        }
    }
    ImGui::TextColored(ImVec4(0.5F, 0.9F, 0.5F, 1), "%d corrected", (int)cnt[1]);
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1, 0.5F, 0.4F, 1), "%d missing", (int)cnt[2]);
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1, 0.8F, 0.3F, 1), "%d flagged", (int)nflag);
    ImGui::SameLine();
    ImGui::TextDisabled("%d auto", (int)cnt[0]);
    ImGui::BeginChild("propcos", ImVec2(0, 0));
    const f32 tw = 46.0F;
    for (s32 i = 0; i < S.nf; i++) {
        const PropFighter &pf = prop_fighter(S.names[i]);
        bool any = false;
        for (size_t c = 0; c < pf.cos.size() && !any; c++) any = prop_shown(S.names[i], (s32)c, pf.cos[c].label);
        if (!any) continue;
        ImGui::TextColored(i == S.cur ? ImVec4(0.6F, 0.85F, 1, 1) : ImVec4(0.85F, 0.85F, 0.85F, 1), "%s", S.disp[i]);
        f32 x = 0;
        for (size_t c = 0; c < pf.cos.size(); c++) {
            const char *lb = pf.cos[c].label;
            if (!prop_shown(S.names[i], (s32)c, lb)) continue;
            char why[96];
            const s32 st = prop_status(S.names[i], (s32)c, lb, why, sizeof why);
            const bool flag = PU.flags.count(prop_flag_key(S.be->game, S.names[i], lb)) != 0;
            const bool cur = i == S.cur && (s32)c == S.cur_cos;
            if (x + tw > ImGui::GetContentRegionAvail().x + x - 4 && x > 0) x = 0;
            else if (x > 0) ImGui::SameLine();
            ImGui::PushID(i * 1000 + (int)c);
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            MeshImage *im = prop_thumb(prop_thumb_key(S.be->game, S.names[i], lb));
            if (ImGui::InvisibleButton("c", ImVec2(tw, tw))) prop_select(i, (s32)c);
            ImDrawList *dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p0, ImVec2(p0.x + tw, p0.y + tw), IM_COL32(30, 32, 38, 255));
            if (im) dl->AddImage((ImTextureID)mesh_image_native(im), p0, ImVec2(p0.x + tw, p0.y + tw));
            else dl->AddText(ImVec2(p0.x + 4, p0.y + tw * 0.5F - 7), IM_COL32(170, 170, 170, 255), lb);
            const ImU32 col = st == 1 ? IM_COL32(110, 220, 110, 255) : st == 2 ? IM_COL32(255, 110, 90, 255) : st == 3 ? IM_COL32(150, 150, 150, 255) : IM_COL32(70, 74, 84, 255);
            dl->AddRect(p0, ImVec2(p0.x + tw, p0.y + tw), cur ? IM_COL32(120, 200, 255, 255) : col, 0, 0, cur ? 3.0F : 2.0F);
            if (flag) dl->AddTriangleFilled(ImVec2(p0.x + tw - 14, p0.y), ImVec2(p0.x + tw, p0.y), ImVec2(p0.x + tw, p0.y + 14), IM_COL32(255, 200, 60, 255));
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s %s: %s%s", S.disp[i], lb, why, flag ? ", flagged" : "");
            if (cur && PU.scroll_to) ImGui::SetScrollHereY(), PU.scroll_to = false;
            ImGui::PopID();
            x += tw + 4;
        }
    }
    ImGui::EndChild();
    ImGui::EndChild();
}

// --- the costume's setup and builds -----------------------------------------------------------------------------------------

// The props suitdraw builds, as the theme's: the sunglasses alone, or the WEEB TRASH decal tee (its pictures' folder, its wide rule).
void prop_props_set()
{
    if (PU.props_theme == PU.theme && (PU.theme != PROP_SUIT || !strcmp(PU.props_set, PU.xset.name))) return;
    PU.props_theme = PU.theme;
    if (PU.theme == PROP_SUIT) {   // (the DOWNWARD SPIRAL theme's: the suit in its set, the glasses with it)
        prop_suit_sets_load(false);
        snprintf(PU.props_set, sizeof PU.props_set, "%s", PU.xset.name);
        suitdraw_set_glasses_style(EYE_GLASSES_SHADES);
        suitdraw_set(true, PU.xset.name, true);
        suitdraw_set_wide(0);
        return;
    }
    if (PU.theme == PROP_GLASSES) {
        suitdraw_set_glasses_style(PU.gstyle);
        suitdraw_set(false, NULL, true);
        suitdraw_set_wide(0);
        return;
    }
    ThemeProp p;
    memset(&p, 0, sizeof p);
    const char *kv[][2] = { { "kind", "shirt" }, { "art", "media" }, { "mode", "decal" }, { "mask", "upper" } };
    for (int k = 0; k < 4; k++) snprintf(p.kv[k].key, sizeof p.kv[k].key, "%s", kv[k][0]), snprintf(p.kv[k].value, sizeof p.kv[k].value, "%s", kv[k][1]);
    p.n = 4;
    // the pictures' folder: --prop-art, else the WEEB TRASH theme's media (suitdraw takes theme_dir/art)
    char tdir[700];
    if (S.args.prop_art && S.args.prop_art[0]) {
        snprintf(tdir, sizeof tdir, "%s", S.args.prop_art);
        char *sl = strrchr(tdir, '/');
        snprintf(p.kv[1].value, sizeof p.kv[1].value, "%s", sl ? sl + 1 : tdir);
        if (sl) *sl = 0;
        else snprintf(tdir, sizeof tdir, ".");
    } else {
        char sd[600];
        snprintf(tdir, sizeof tdir, "%s/weeb_trash", theme_sample_dir(sd, sizeof sd));
    }
    suitdraw_set_props(&p, 1, tdir);
    snprintf(PU.art_dir, sizeof PU.art_dir, "%s", weebart_dir());
    PU.wide = 0;
    char td[600], dir[700];
    snprintf(dir, sizeof dir, "%s/weeb_trash", theme_sample_dir(td, sizeof td));
    Theme *t = (Theme *)calloc(1, sizeof *t);
    char err[256] = "";
    if (theme_load(t, dir, err, sizeof err) == 0) PU.wide = t->def.wide;
    free(t);
    prop_log("shirt: pictures %s (%d), wide %.2f", PU.art_dir, weebart_count(), (double)(PU.wide * 0.01F));
}

void prop_release()
{
    if (PU.sd) suitdraw_release(PU.sd);
    if (PU.sd_saved) suitdraw_release(PU.sd_saved);
    PU.sd = PU.sd_saved = NULL;
}

// The costume's builds: the edited and (the shirt) the saved, each through the match's own build.
void prop_build(bool both)
{
    const s32 keep_motion = S.motion;
    const f32 keep_frame = S.frame;
    if (PU.theme == PROP_GLASSES) {
        if (!PU.sd) PU.sd = suitdraw_build_own(S.be, S.m.fighter, S.m.costume.slot);
    } else if (PU.theme == PROP_SUIT) {
        prop_props_set();
        prop_suit_build(both);
    } else {
        for (int pass = both ? 0 : 1; pass < 2; pass++) {
            SuitDrawn *&d = pass ? PU.sd : PU.sd_saved;
            if (d) suitdraw_release(d), d = NULL;
            suitdraw_edit_box(S.be->game, S.m.fighter, pass ? &PU.sh.box : NULL);
            if (PU.wa) weebart_set_face(PU.wa, pass ? PU.sh.face : PU.sh_saved.face, -1);
            d = suitdraw_build_own(S.be, S.m.fighter, S.m.costume.slot);
        }
        suitdraw_edit_box(S.be->game, S.m.fighter, NULL);
        if (PU.wa) weebart_set_face(PU.wa, PU.sh.face, -1);
        snprintf(PU.build_log, sizeof PU.build_log, "%s", suitdraw_log(PU.sd));
    }
    PU.want_build = false;
    S.motion = keep_motion, S.frame = keep_frame, S.sk_motion = -2;
}

// The bind pose's frame for the boxes: the root joint (the anchor the boxes are measured from) and the body's extent.
void prop_bind_measure()
{
    PU.bind_ok = false;
    const s32 keep_motion = S.motion;
    const f32 keep_frame = S.frame;
    suitdraw_set_wide(0);
    if (!eye_pose(STUDIO_MOTION_REST, 0)) {
        S.motion = keep_motion, S.frame = keep_frame;
        return;
    }
    const s32 nj = S.be->bones ? S.be->bones(&S.m, NULL, NULL, 0) : 0;
    std::vector<char> jn((size_t)(nj > 0 ? nj : 1) * 32, 0);
    std::vector<s16> jp((size_t)(nj > 0 ? nj : 1), -1);
    if (nj > 0) S.be->bones(&S.m, (char (*)[32])jn.data(), jp.data(), nj);
    s32 root = 0;
    for (s32 j = 0; j < nj; j++)
        if (jp[(size_t)j] < 0) {
            root = j;
            break;
        }
    u32 nw = 0;
    const RmMtx34 *w = S.be->pose_joints ? S.be->pose_joints(&S.m, &nw) : NULL;
    PU.anchor[0] = PU.anchor[1] = PU.anchor[2] = 0;
    if (w && (u32)root < nw) PU.anchor[0] = w[root].m[0][3], PU.anchor[1] = w[root].m[1][3], PU.anchor[2] = w[root].m[2][3];
    snprintf(PU.anchor_name, sizeof PU.anchor_name, "%s", nj > 0 ? &jn[(size_t)root * 32] : "root");
    V3 mn = v3(1e30F, 1e30F, 1e30F), mx = v3(-1e30F, -1e30F, -1e30F);
    const RmModel *rm = S.m.rm;
    for (u32 pi = 0; pi < s_nparts; pi++) {
        const RmPart *pt = &rm->p[s_parts[pi]];
        for (u32 di = 0; di < pt->ndraws; di++) {
            const RmDraw *d = &rm->d[pt->first_draw + di];
            for (u32 i = 0; i < d->count; i++) {
                const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                mn = v3(fminf(mn.x, q[0]), fminf(mn.y, q[1]), fminf(mn.z, q[2])), mx = v3(fmaxf(mx.x, q[0]), fmaxf(mx.y, q[1]), fmaxf(mx.z, q[2]));
            }
        }
    }
    PU.bmin = mn, PU.bmax = mx;
    PU.bind_ok = mx.x > mn.x;
    S.motion = keep_motion, S.frame = keep_frame, S.sk_motion = -2;
}

void prop_pic_load()
{
    mesh_image_destroy(PU.pic);
    PU.pic = NULL, PU.pic_w = PU.pic_h = 0, PU.pic_path[0] = 0;
    if (!PU.wa) return;
    int w, h, ch;
    u8 *px = smimg_load(PU.wa->image, &w, &h, &ch, 4);
    if (!px) return;
    RmImage im = { (u16)w, (u16)h, px };
    PU.pic = mesh_image_upload(&im, true, false);
    stbi_image_free(px);
    PU.pic_w = w, PU.pic_h = h;
    snprintf(PU.pic_path, sizeof PU.pic_path, "%s", PU.wa->image);
}

bool prop_shirt_same(const PropShirt &a, const PropShirt &b) { return !memcmp(&a.box, &b.box, sizeof a.box) && !memcmp(a.face, b.face, sizeof a.face); }

void prop_undo_push()
{
    if (PU.theme == PROP_GLASSES) {
        if (PU.gucur >= 0 && PU.gucur < (s32)PU.gundo.size() && !memcmp(&PU.gundo[(size_t)PU.gucur], &EU.cur, sizeof EU.cur)) return;
        while ((s32)PU.gundo.size() > PU.gucur + 1) PU.gundo.pop_back();
        PU.gundo.push_back(EU.cur), PU.gucur = (s32)PU.gundo.size() - 1;
    } else if (PU.theme == PROP_SUIT) {
        if (PU.xucur >= 0 && PU.xucur < (s32)PU.xundo.size()) {
            const PropSuitUndo &u = PU.xundo[(size_t)PU.xucur];
            if (prop_suit_same(u.su, PU.su) && prop_suit_set_same(u.set, PU.xset) && !memcmp(&u.tune, &PU.xtune, sizeof u.tune)) return;
        }
        while ((s32)PU.xundo.size() > PU.xucur + 1) PU.xundo.pop_back();
        PU.xundo.push_back(PropSuitUndo{ PU.su, PU.xset, PU.xtune }), PU.xucur = (s32)PU.xundo.size() - 1;
    } else {
        if (PU.sucur >= 0 && PU.sucur < (s32)PU.sundo.size() && prop_shirt_same(PU.sundo[(size_t)PU.sucur], PU.sh)) return;
        while ((s32)PU.sundo.size() > PU.sucur + 1) PU.sundo.pop_back();
        PU.sundo.push_back(PU.sh), PU.sucur = (s32)PU.sundo.size() - 1;
    }
}

void prop_shirt_changed(bool box)
{
    if (PU.wa) weebart_set_face(PU.wa, PU.sh.face, -1);
    if (box || !suitdraw_decal_refit(PU.sd, PU.sh.face)) PU.want_build = true, PU.build_at = SDL_GetTicks() / 1000.0 + (box ? 0.15 : 0.0);
}

void prop_undo_go(s32 to)
{
    if (PU.theme == PROP_GLASSES) {
        if (to < 0 || to >= (s32)PU.gundo.size()) return;
        PU.gucur = to, EU.cur = PU.gundo[(size_t)to], EU.dirty = true;
    } else if (PU.theme == PROP_SUIT) {
        if (to < 0 || to >= (s32)PU.xundo.size()) return;
        const PropSuitUndo &u = PU.xundo[(size_t)to];
        PU.xucur = to, PU.su = u.su, PU.xset = u.set, PU.xtune = u.tune;
        prop_suit_changed(true);
    } else {
        if (to < 0 || to >= (s32)PU.sundo.size()) return;
        const bool box = memcmp(&PU.sundo[(size_t)to].box, &PU.sh.box, sizeof PU.sh.box) != 0;
        PU.sucur = to, PU.sh = PU.sundo[(size_t)to];
        prop_shirt_changed(box);
    }
}

bool prop_dirty()
{
    if (PU.theme == PROP_GLASSES) return EU.cur_set && (PU.gdirty || memcmp(&EU.cur, &PU.ga_saved, sizeof EU.cur) != 0);
    if (PU.theme == PROP_SUIT) return prop_suit_dirty();
    return !prop_shirt_same(PU.sh, PU.sh_saved);
}

s32 prop_ucur() { return PU.theme == PROP_GLASSES ? PU.gucur : PU.theme == PROP_SUIT ? PU.xucur : PU.sucur; }
s32 prop_usize() { return (s32)(PU.theme == PROP_GLASSES ? PU.gundo.size() : PU.theme == PROP_SUIT ? PU.xundo.size() : PU.sundo.size()); }

// The regions bake the match's tee needs (suitdraw.h): written for this costume when it has none (the suit tab's setup writes it).
void prop_ensure_bake(bool force)
{
    char p[900];
    struct stat st;
    if (!suitdraw_bake_path(p, sizeof p, S.be->game, S.m.fighter, S.m.costume.slot, false)) return;
    if (!force && stat(p, &st) == 0) return;
    const s32 keep_motion = S.motion;
    const f32 keep_frame = S.frame;
    suit_model_changed();
    suit_setup(false);
    suitdraw_set_dirs(S.args.suit_dir, S.args.eyeline_dir);   // (the suit tab's setup sets the suits' alone)
    S.motion = keep_motion, S.frame = keep_frame, S.sk_motion = -2;
    char bk[96];
    snprintf(bk, sizeof bk, "%s/%s/%d", S.be->game, S.m.fighter, (int)S.m.costume.slot);
    PU.bakes.erase(bk);
    prop_log("%s %s: the regions bake written (%s)", S.m.fighter, S.m.costume.label, p);
}

void prop_setup()
{
    char key[160];
    snprintf(key, sizeof key, "%s/%s/%s/%d", kPropTheme[PU.theme], S.be->game, S.m.fighter, (int)S.m.costume.slot);
    if (PU.setup && !strcmp(key, PU.key)) return;
    snprintf(PU.key, sizeof PU.key, "%s", key);
    PU.setup = true, PU.setup_cos = S.cur_cos;
    prop_release();
    prop_props_set();
    if (!PU.flags_loaded) prop_flags_load();
    PU.ab = false, PU.gizmo = false, PU.modal = 0, PU.bdrag = PU.fdrag = -1, PU.thumb_wait = 0, PU.msg[0] = 0, PU.pose_last = -100;
    PU.gundo.clear(), PU.sundo.clear(), PU.xundo.clear(), PU.gucur = PU.sucur = PU.xucur = -1;
    PU.need_frame = true, PU.gdirty = false;
    if (PU.theme == PROP_SUIT) {
        prop_suit_setup();
    } else if (PU.theme == PROP_GLASSES) {
        eye_setup(false);
        PU.ga_saved = EU.cur;
        PU.reslot_pick = EU.cur.slot;
        prop_build(true);
        prop_log("glasses %s %s %s: %s slot %d off (%.3f %.3f %.3f) rot (%.1f %.1f %.1f) scale %.3f%s", S.be->game, S.m.fighter, S.m.costume.label,
                 EU.cur_set ? EU.cur.how : "none", (int)EU.cur.slot, (double)EU.cur.off[0], (double)EU.cur.off[1], (double)EU.cur.off[2], (double)EU.cur.rot[0],
                 (double)EU.cur.rot[1], (double)EU.cur.rot[2], (double)EU.cur.scale, EU.cost_override ? " (the costume's own)" : "");
    } else {
        prop_dbf_open();
        PU.sh_block = decalbox_get(PU.dbf, S.be->game, S.m.fighter, &PU.sh.box);
        PU.wa = weebart_find_kind(S.be->game, S.m.fighter, S.cur_cos);
        prop_face_det(PU.wa, PU.face_det);
        if (PU.wa) memcpy(PU.sh.face, PU.wa->face, sizeof PU.sh.face);
        else PU.sh.face[0] = PU.sh.face[1] = 0.5F, PU.sh.face[2] = PU.sh.face[3] = 0.0F;
        PU.sh_saved = PU.sh;
        prop_pic_load();
        prop_ensure_bake(false);
        prop_bind_measure();
        prop_build(true);
        const DecalBox &b = PU.sh.box;
        prop_log("shirt %s %s %s: %s side %c front %s[%.2f %.2f %.2f %.2f] back %s[%.2f %.2f %.2f %.2f] skip %d cut %d keep %d face [%.3f %.3f %.3f %.3f]%s; %s",
                 S.be->game, S.m.fighter, S.m.costume.label, PU.sh_block ? "block" : "no block", b.side ? b.side : '-', b.has[0] ? "" : "(none) ", (double)b.box[0][0],
                 (double)b.box[0][1], (double)b.box[0][2], (double)b.box[0][3], b.has[1] ? "" : "(none) ", (double)b.box[1][0], (double)b.box[1][1], (double)b.box[1][2],
                 (double)b.box[1][3], (int)b.skip, (int)b.ncut, (int)b.nkeep, (double)PU.sh.face[0], (double)PU.sh.face[1], (double)PU.sh.face[2], (double)PU.sh.face[3],
                 PU.wa && PU.wa->face_src == 2 ? " (fixed)" : "", PU.build_log);
    }
    prop_undo_push();
}

// --- saving ----------------------------------------------------------------------------------------------------------------

void prop_save();

// Moving to another fighter or costume saves the one left (request_load calls this before the selection's load). The
// callers move S.cur_cos first, and the savers read it (a costume's own block or the fighter's), so it is put back to
// the costume being left for the save. Not for scripted runs ($SM_PROP_EDIT): they save when they say so.
void prop_autosave()
{
    if (S.tab != TAB_PROP || !S.have || !PU.setup || getenv("SM_PROP_EDIT") || !prop_dirty()) return;
    const s32 keep = S.cur_cos;
    S.cur_cos = PU.setup_cos;
    prop_save();
    S.cur_cos = keep;
    prop_log("auto-saved on leaving %s %s", S.m.fighter, S.m.costume.label);
}

void prop_save()
{
    if (PU.theme == PROP_SUIT) {
        prop_suit_save();
    } else if (PU.theme == PROP_GLASSES) {
        if (!EU.cur_set) return;
        eye_save_current();
        PU.ga_saved = EU.cur, PU.gdirty = false;
        snprintf(PU.msg, sizeof PU.msg, "%s", EU.msg);
    } else {
        prop_dbf_open();
        DecalBox &b = PU.sh.box;
        const bool says = b.has[0] || b.has[1] || b.skip || b.ncut || b.nkeep;
        char path[900];
        snprintf(path, sizeof path, "%s/decal_boxes.toml", prop_suits_dir());
        bool ok = true;
        if (says || PU.sh_block) {
            char cmt[200], a[3][24];
            for (int k = 0; k < 3; k++) decalbox_num(a[k], sizeof a[k], PU.anchor[k]);
            char hh[24];
            decalbox_num(hh, sizeof hh, PU.bmax.y - PU.bmin.y);
            snprintf(cmt, sizeof cmt, "anchor %s at the bind pose (%s, %s, %s); height %s", PU.anchor_name, a[0], a[1], a[2], hh);
            if (b.has[0] && !b.has[1]) b.side = b.side == '2' ? 'f' : b.side;
            decalbox_put(PU.dbf, S.be->game, S.m.fighter, &b, cmt);
            ok = decalbox_save(PU.dbf, path);
            PU.sh_block = true;
        }
        bool fok = true;
        if (PU.wa && memcmp(PU.sh.face, PU.sh_saved.face, sizeof PU.sh.face)) {
            fok = prop_face_save(PU.wa, PU.sh.face, PU.face_det);
            bool det = true;
            for (int k = 0; k < 4; k++) det &= fabsf(PU.sh.face[k] - PU.face_det[k]) < 1e-4F;
            weebart_set_face(PU.wa, PU.sh.face, det ? (PU.face_det[2] > 0.0F ? 1 : 0) : 2);
        }
        snprintf(PU.msg, sizeof PU.msg, "%s %s%s", ok ? "saved" : "couldn't write", path, fok ? "" : " (the face box: couldn't write faces_fix.toml)");
        PU.sh_saved = PU.sh;
        prop_build(true);
    }
    // what the match needs for this costume: its regions bake again (the suit tab's setup), the thumbnail again
    if (PU.theme == PROP_SHIRT || (PU.theme == PROP_GLASSES && (strcmp(S.be->game, "ssb64") == 0 || strcmp(S.be->game, "melee") == 0))) {
        char p[900];
        struct stat st;
        if (suitdraw_bake_path(p, sizeof p, S.be->game, S.m.fighter, S.m.costume.slot, false) && stat(p, &st) == 0) prop_ensure_bake(true);
    }
    PU.thumbs.erase(prop_thumb_key(S.be->game, S.m.fighter, S.m.costume.label));
    PU.thumb_none.erase(prop_thumb_key(S.be->game, S.m.fighter, S.m.costume.label));
    PU.thumb_wait = 0;
    prop_log("saved %s %s %s: %s", kPropTheme[PU.theme], S.m.fighter, S.m.costume.label, PU.msg);
}

// --- the glasses' edits ----------------------------------------------------------------------------------------------------

void prop_glasses_edit()
{
    eye_edit();
}

// A world move of the glasses as their offset (off is in the anchor's frame, in units of its width, in the slot's space).
void prop_glasses_move(V3 dw)
{
    EyeAnchor &a = EU.cur;
    if (!EU.cur_set || a.slot < 0 || (u32)a.slot >= s_npal) return;
    EyeAnchor z = a;
    z.off[0] = z.off[1] = z.off[2] = z.rot[0] = z.rot[1] = z.rot[2] = 0, z.scale = 1.0F;
    Mat43 L;
    eye_anchor_matrix(&z, &L);   // rows: right, up, fwd x width (slot space)
    const Mat43 &P = s_pal[a.slot];
    f32 W[3][3];   // the columns: each frame axis x width, in world
    for (int k = 0; k < 3; k++)
        for (int j = 0; j < 3; j++) W[j][k] = L.m[k][0] * P.m[0][j] + L.m[k][1] * P.m[1][j] + L.m[k][2] * P.m[2][j];
    const f32 det = W[0][0] * (W[1][1] * W[2][2] - W[1][2] * W[2][1]) - W[0][1] * (W[1][0] * W[2][2] - W[1][2] * W[2][0]) + W[0][2] * (W[1][0] * W[2][1] - W[1][1] * W[2][0]);
    if (fabsf(det) < 1e-12F) return;
    const f32 b[3] = { dw.x, dw.y, dw.z };
    f32 x[3];
    for (int c = 0; c < 3; c++) {   // (Cramer)
        f32 M[3][3];
        memcpy(M, W, sizeof M);
        for (int r = 0; r < 3; r++) M[r][c] = b[r];
        x[c] = (M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0]) + M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0])) / det;
    }
    for (int k = 0; k < 3; k++) a.off[k] += x[k];
    prop_glasses_edit();
}

void prop_glasses_reslot(s32 slot)
{
    const s32 km = S.motion;
    const f32 kf = S.frame;
    EyeAnchor a = EU.cur;
    a.has_reslot = true, a.reslot = slot;
    if (eye_reslot(a)) {
        EU.cur = a;
        EU.dirty = true;
        snprintf(PU.msg, sizeof PU.msg, "moved onto slot %d (the glasses kept where they were at the wait pose)", (int)a.slot);
    } else {
        snprintf(PU.msg, sizeof PU.msg, "no slot to move onto");
    }
    S.motion = km, S.frame = kf, S.sk_motion = -2;
}

// The frame re-made at the bind pose (eye_bind_level): level, facing the model's +z, on its midline, the tweaks cleared.
void prop_glasses_bind()
{
    const s32 km = S.motion;
    const f32 kf = S.frame;
    EyeAnchor a = EU.cur;
    if (eye_bind_level(a)) {
        EU.cur = a;
        EU.dirty = true;
        prop_glasses_edit();
        snprintf(PU.msg, sizeof PU.msg, "levelled at the bind pose (facing +z, on the midline; tweaks cleared)");
    } else {
        snprintf(PU.msg, sizeof PU.msg, "no bind pose to level at");
    }
    S.motion = km, S.frame = kf, S.sk_motion = -2;
}

// Costume 0's tweak (the fighter's block) into this costume.
void prop_glasses_from_c0()
{
    eye_open_file();
    const EyeAnchor *base = eyefile_get(EU.file, S.m.fighter, NULL);
    if (!base) return;
    memcpy(EU.cur.off, base->off, sizeof EU.cur.off), memcpy(EU.cur.rot, base->rot, sizeof EU.cur.rot), EU.cur.scale = base->scale;
    prop_glasses_edit();
}

// This costume's tweak onto every costume of the fighter: the fighter's block takes it, the costume blocks inherit it (their own frames
// kept: another model's slots). Saved with the next save.
void prop_glasses_to_all()
{
    eye_open_file();
    EyeAnchor *base = eyefile_get(EU.file, S.m.fighter, NULL);
    if (!base) {
        base = eyefile_put(EU.file, S.m.fighter, NULL);
        *base = EU.cur;
    }
    memcpy(base->off, EU.cur.off, sizeof base->off), memcpy(base->rot, EU.cur.rot, sizeof base->rot), base->scale = EU.cur.scale;
    snprintf(base->how, sizeof base->how, "manual");
    const PropFighter &pf = prop_fighter(S.m.fighter);
    s32 n = 0;
    for (const PropCostume &c : pf.cos) {
        char k[16];
        eye_costume_key(c.label, k, sizeof k);
        EyeAnchor *e = eyefile_get(EU.file, S.m.fighter, k);
        if (!e) continue;
        memset(e->off, 0, sizeof e->off), memset(e->rot, 0, sizeof e->rot), e->scale = 1.0F, e->no_inherit = false;
        n++;
    }
    EU.dirty = true;
    snprintf(PU.msg, sizeof PU.msg, "the tweak goes on every costume (%d with their own frame inherit it): save to write it", (int)n);
    PU.gdirty = true;
}

void prop_glasses_reset_auto()
{
    eye_setup(true);
    EU.cur.off[0] = EU.cur.off[1] = EU.cur.off[2] = EU.cur.rot[0] = EU.cur.rot[1] = EU.cur.rot[2] = 0, EU.cur.scale = 1.0F;
    snprintf(EU.cur.how, sizeof EU.cur.how, "auto");
    EU.dirty = true;
    snprintf(PU.msg, sizeof PU.msg, "the detection's anchor, no tweaks (save to write it)");
}

// The glasses' style drawn in the view (nothing saved: a theme picks its own; the anchor is the same).
void prop_glasses_style(s32 gs)
{
    PU.gstyle = gs == EYE_GLASSES_ROUND ? EYE_GLASSES_ROUND : EYE_GLASSES_SHADES;
    if (PU.theme == PROP_GLASSES) suitdraw_set_glasses_style(PU.gstyle);
}

void prop_glasses_panel()
{
    EyeAnchor &a = EU.cur;
    if (!EU.cur_set) {
        ImGui::TextColored(ImVec4(1, 0.5F, 0.4F, 1), "no anchor: %s", EU.msg);
        if (ImGui::Button("reset to auto (detect)")) prop_glasses_reset_auto(), prop_undo_push();
        return;
    }
    ImGui::TextColored(!strcmp(a.how, "none") ? ImVec4(1, 0.5F, 0.4F, 1) : a.drift < 0.06F ? ImVec4(0.5F, 0.9F, 0.5F, 1) : ImVec4(1, 0.8F, 0.3F, 1),
                       "%s: slot %d, drift %.3f, eyes %d", a.how, (int)a.slot, (double)a.drift, (int)a.eyes);
    if (!strcmp(a.how, "none")) ImGui::TextWrapped("how = \"none\": a match draws no glasses on this costume until it is corrected (any edit makes it manual)");
    ImGui::TextDisabled("%s", EU.cost_override ? "editing this costume's own block" : S.cur_cos > 0 ? "editing the fighter's block (every costume without its own)" : "editing the fighter's block");
    {   // the style drawn: one anchor for both (MLG and DOWNWARD SPIRAL wear the shades, WEEB TRASH the round ones)
        ImGui::TextDisabled("style");
        s32 gs = PU.gstyle;
        ImGui::SameLine();
        if (ImGui::RadioButton("shades (MLG, DOWNWARD SPIRAL)", gs == EYE_GLASSES_SHADES)) gs = EYE_GLASSES_SHADES;
        ImGui::SameLine();
        if (ImGui::RadioButton("round (WEEB TRASH)", gs == EYE_GLASSES_ROUND)) gs = EYE_GLASSES_ROUND;
        if (gs != PU.gstyle) prop_glasses_style(gs);
    }
    ImGui::SeparatorText("tweak");
    bool commit = false;
    if (ImGui::DragFloat("left / right", &a.off[0], 0.002F, -2.0F, 2.0F, "%.3f")) prop_glasses_edit();
    commit |= ImGui::IsItemDeactivatedAfterEdit();
    if (ImGui::DragFloat("down / up", &a.off[1], 0.002F, -2.0F, 2.0F, "%.3f")) prop_glasses_edit();
    commit |= ImGui::IsItemDeactivatedAfterEdit();
    if (ImGui::DragFloat("back / out", &a.off[2], 0.002F, -2.0F, 2.0F, "%.3f")) prop_glasses_edit();
    commit |= ImGui::IsItemDeactivatedAfterEdit();
    if (ImGui::DragFloat("pitch", &a.rot[0], 0.25F, -180.0F, 180.0F, "%.1f deg")) prop_glasses_edit();
    commit |= ImGui::IsItemDeactivatedAfterEdit();
    if (ImGui::DragFloat("yaw", &a.rot[1], 0.25F, -180.0F, 180.0F, "%.1f deg")) prop_glasses_edit();
    commit |= ImGui::IsItemDeactivatedAfterEdit();
    if (ImGui::DragFloat("roll", &a.rot[2], 0.25F, -180.0F, 180.0F, "%.1f deg")) prop_glasses_edit();
    commit |= ImGui::IsItemDeactivatedAfterEdit();
    if (ImGui::DragFloat("width scale", &a.scale, 0.005F, 0.1F, 4.0F, "%.3f")) prop_glasses_edit();
    commit |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::TextDisabled("offsets in eye spans (%.3g units); the view: drag the yellow ring, arrows / page up, down nudge", (double)a.width);
    ImGui::SeparatorText("slot");
    {
        char cur[64];
        snprintf(cur, sizeof cur, "slot %d", (int)PU.reslot_pick);
        ImGui::SetNextItemWidth(200);
        if (ImGui::BeginCombo("##reslot", PU.reslot_pick == -1 ? "auto (the surface it sits on)" : cur)) {
            if (ImGui::Selectable("auto (the surface it sits on)", PU.reslot_pick == -1)) PU.reslot_pick = -1;
            for (size_t i = 0; i < EU.det.cand.size(); i++) {
                const EyeCand &c = EU.det.cand[i];
                char lb[96];
                snprintf(lb, sizeof lb, "slot %d  drift %.3f  %u verts%s##c%d", (int)c.slot, (double)c.drift, c.count, c.slot == a.slot ? "  (now)" : "", (int)i);
                if (ImGui::Selectable(lb, c.slot == PU.reslot_pick)) PU.reslot_pick = c.slot;
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80);
        ImGui::InputInt("##slotn", &PU.reslot_pick, 0);
        ImGui::SameLine();
        if (ImGui::Button("reslot")) prop_glasses_reslot(PU.reslot_pick), commit = true;
        if (ImGui::Button("level at the bind pose")) prop_glasses_bind(), commit = true;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("the frame re-made at the bind pose: level, facing the model's front, on its midline; tweaks cleared");
        ImGui::TextDisabled("moves the anchor onto that slot, the glasses kept where they are at the wait pose");
    }
    ImGui::SeparatorText("costumes");
    if (S.cur_cos > 0) {
        if (ImGui::Checkbox("this costume's own block", &EU.cost_override)) EU.dirty = true, PU.gdirty = true;
        ImGui::SameLine();
        if (ImGui::Button("copy from costume 0")) prop_glasses_from_c0(), commit = true;
    }
    if (ImGui::Button("copy to all costumes")) prop_glasses_to_all(), commit = true;
    ImGui::SameLine();
    if (ImGui::Button("reset to auto")) prop_glasses_reset_auto(), commit = true;
    if (commit) prop_undo_push();
}

// --- the shirt's edits -----------------------------------------------------------------------------------------------------

// The picture with its face box (drag inside to move, the corners to resize, shift-drag to draw a new one) and the box's fit preview.
void prop_picture_panel(f32 w)
{
    if (!PU.wa) {
        ImGui::TextColored(ImVec4(1, 0.5F, 0.4F, 1), "no picture for this costume (art.toml)");
        return;
    }
    ImGui::TextWrapped("%s (%s)", PU.wa->character, strrchr(PU.wa->image, '/') ? strrchr(PU.wa->image, '/') + 1 : PU.wa->image);
    if (!PU.pic || PU.pic_w <= 0) {
        ImGui::TextDisabled("the picture doesn't load");
        return;
    }
    const f32 sc = fminf(w / (f32)PU.pic_w, 300.0F / (f32)PU.pic_h);
    const ImVec2 sz((f32)PU.pic_w * sc, (f32)PU.pic_h * sc);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddImage((ImTextureID)mesh_image_native(PU.pic), p0, ImVec2(p0.x + sz.x, p0.y + sz.y));
    ImGui::InvisibleButton("pic", sz);
    f32 *F = PU.sh.face;
    const bool has = F[2] > 0.0F && F[3] > 0.0F;
    const f32 *shown = has ? F : kSuitNoFaceBox;
    const ImVec2 a(p0.x + shown[0] * sz.x, p0.y + shown[1] * sz.y), b(p0.x + (shown[0] + shown[2]) * sz.x, p0.y + (shown[1] + shown[3]) * sz.y);
    dl->AddRect(a, b, has ? IM_COL32(80, 255, 120, 255) : IM_COL32(255, 160, 80, 200), 0, 0, 2.0F);
    const ImVec2 m = ImGui::GetIO().MousePos;
    const ImVec2 cn[4] = { a, ImVec2(b.x, a.y), b, ImVec2(a.x, b.y) };
    for (int k = 0; k < 4 && has; k++) dl->AddRectFilled(ImVec2(cn[k].x - 4, cn[k].y - 4), ImVec2(cn[k].x + 4, cn[k].y + 4), IM_COL32(80, 255, 120, 255));
    if (ImGui::IsItemActivated()) {
        PU.fdrag = 9;
        for (int k = 0; k < 4 && has; k++)
            if (fabsf(m.x - cn[k].x) < 8 && fabsf(m.y - cn[k].y) < 8) PU.fdrag = k;
        if (PU.fdrag == 9 && has && !ImGui::GetIO().KeyShift && m.x > a.x && m.x < b.x && m.y > a.y && m.y < b.y) PU.fdrag = 8;
        PU.fdrag_m0 = m;
        memcpy(PU.fdrag_face, F, sizeof PU.fdrag_face);
    }
    if (ImGui::IsItemActive() && PU.fdrag >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0F)) {
        const f32 dx = (m.x - PU.fdrag_m0.x) / sz.x, dy = (m.y - PU.fdrag_m0.y) / sz.y;
        const f32 *o = PU.fdrag_face;
        f32 x0 = o[0], y0 = o[1], x1 = o[0] + o[2], y1 = o[1] + o[3];
        if (PU.fdrag == 8) x0 += dx, x1 += dx, y0 += dy, y1 += dy;
        else if (PU.fdrag == 9) x0 = (PU.fdrag_m0.x - p0.x) / sz.x, y0 = (PU.fdrag_m0.y - p0.y) / sz.y, x1 = (m.x - p0.x) / sz.x, y1 = (m.y - p0.y) / sz.y;
        else {
            if (PU.fdrag == 0 || PU.fdrag == 3) x0 += dx;
            else x1 += dx;
            if (PU.fdrag <= 1) y0 += dy;
            else y1 += dy;
        }
        if (x1 < x0) std::swap(x0, x1);
        if (y1 < y0) std::swap(y0, y1);
        x0 = fmaxf(0.0F, x0), y0 = fmaxf(0.0F, y0), x1 = fminf(1.0F, x1), y1 = fminf(1.0F, y1);
        if (x1 - x0 > 0.01F && y1 - y0 > 0.01F) {
            F[0] = x0, F[1] = y0, F[2] = x1 - x0, F[3] = y1 - y0;
            prop_shirt_changed(false);
        }
    }
    if (ImGui::IsItemDeactivated()) PU.fdrag = -1, prop_undo_push();
    ImGui::TextDisabled("face box: drag it, its corners; shift-drag a new one");
    if (ImGui::Button("the detector's")) memcpy(F, PU.face_det, sizeof PU.face_det), prop_shirt_changed(false), prop_undo_push();
    ImGui::SameLine();
    if (ImGui::Button("no face (a portrait's head)")) F[0] = F[1] = 0.5F, F[2] = F[3] = 0.0F, prop_shirt_changed(false), prop_undo_push();
    ImGui::SameLine();
    ImGui::TextDisabled(PU.wa->face_src == 2 ? "(fixed by hand)" : PU.wa->face_src == 1 ? "(detector)" : "(none found)");
    // the fit preview: the box's shape with the picture as suit_decal_fit places it
    const DecalBox &bx = PU.sh.box;
    const char sd = decalbox_side(&bx);
    const int k = sd == 'b' ? 1 : 0;
    if (!sd) {
        ImGui::TextDisabled("no box: the picture goes at the rule's place (data/suits/README.md \"The decal tee\")");
        return;
    }
    const f32 bw = bx.box[k][2] - bx.box[k][0], bh = bx.box[k][3] - bx.box[k][1];
    SuitDecalFit fit;
    suit_decal_fit(has ? F : NULL, (f32)PU.pic_w / (f32)PU.pic_h, bw, bh, !strcmp(S.m.fighter, "gamewatch") ? SUIT_FIT_COVER : SUIT_FIT_BOX, &fit);
    ImGui::Text("the %s box: %s", k ? "back" : "front",
                !strcmp(S.m.fighter, "gamewatch") ? "cover (the whole picture over the body)" : fit.tall ? "tall: the face's square as wide as the box, at its top" : "long: the face stretched to fill the box");
    const f32 pv = 150.0F, ks = pv / fmaxf(bw, bh);
    const ImVec2 q0 = ImGui::GetCursorScreenPos();
    const ImVec2 c(q0.x + pv * 0.5F + 20.0F, q0.y + pv * 0.5F + 10.0F);
    const ImVec2 r0(c.x - bw * ks * 0.5F, c.y - bh * ks * 0.5F), r1(c.x + bw * ks * 0.5F, c.y + bh * ks * 0.5F);
    ImGui::Dummy(ImVec2(pv + 40.0F, pv + 20.0F));
    dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(q0.x, q0.y), ImVec2(q0.x + pv + 40.0F, q0.y + pv + 20.0F), IM_COL32(24, 26, 31, 255));
    // the picture: its point uv at dy above the box's centre (y up in the world, down on the screen)
    const ImVec2 pc(c.x, c.y - fit.dy * ks);
    const ImVec2 i0(pc.x - fit.uv[0] * fit.pic_w * ks, pc.y - fit.uv[1] * fit.pic_h * ks);
    const ImVec2 i1(i0.x + fit.pic_w * ks, i0.y + fit.pic_h * ks);
    dl->AddImage((ImTextureID)mesh_image_native(PU.pic), i0, i1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, 60));
    dl->PushClipRect(r0, r1, true);
    dl->AddImage((ImTextureID)mesh_image_native(PU.pic), i0, i1);
    dl->PopClipRect();
    dl->AddRect(r0, r1, IM_COL32(255, 220, 60, 255), 0, 0, 2.0F);
}

void prop_box_set(int k, const f32 v[4])
{
    DecalBox &b = PU.sh.box;
    const bool had = b.has[0] || b.has[1];
    memcpy(b.box[k], v, sizeof b.box[k]);
    b.has[k] = v[2] > v[0] && v[3] > v[1];
    if (!had || !b.has[k ^ 1]) b.side = k ? 'b' : 'f';   // (a box on one side alone sets it, as the page does)
}

// The joints' list: each with its class and whether the picture goes on it; a tick overrides its class (cut / keep in the file).
void prop_joints_panel()
{
    const int n = suitdraw_decal_njoints(PU.sd);
    if (!n) {
        ImGui::TextDisabled("(the joints show once the fighter has a box: draw one in the front or back view)");
        return;
    }
    DecalBox &b = PU.sh.box;
    ImGui::BeginChild("joints", ImVec2(0, 200), ImGuiChildFlags_Borders);
    for (int i = 0; i < n; i++) {
        const char *nm;
        int cls, ov;
        bool in;
        unsigned vc;
        if (!suitdraw_decal_joint(PU.sd, i, &nm, &cls, &in, &ov, &vc) || !vc) continue;
        s32 own = 0;   // this joint's own override: 1 keep, 2 cut
        for (s32 q = 0; q < b.ncut; q++) own = strcmp(b.cut[q], nm) ? own : 2;
        for (s32 q = 0; q < b.nkeep; q++) own = strcmp(b.keep[q], nm) ? own : 1;
        bool on = in;
        char lb[96];
        snprintf(lb, sizeof lb, "%s##j%d", nm, i);
        if (own) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.85F, 0.3F, 1));
        if (ImGui::Checkbox(lb, &on)) {
            auto drop = [](char (*l)[32], s32 *m, const char *x) {
                s32 o = 0;
                for (s32 q = 0; q < *m; q++)
                    if (strcmp(l[q], x)) memmove(l[o++], l[q], 32);
                *m = o;
            };
            drop(b.cut, &b.ncut, nm), drop(b.keep, &b.nkeep, nm);
            if (!own && on && b.nkeep < DECALBOX_JOINTS) snprintf(b.keep[b.nkeep++], 32, "%s", nm);
            if (!own && !on && b.ncut < DECALBOX_JOINTS) snprintf(b.cut[b.ncut++], 32, "%s", nm);
            prop_shirt_changed(true), prop_undo_push();
        }
        if (own) ImGui::PopStyleColor();
        ImGui::SameLine(200);
        ImGui::TextDisabled("%s, %u verts%s", kSuitDjName[cls], vc, own == 2 ? ", cut here" : own == 1 ? ", kept here" : ov ? " (from above)" : "");
    }
    ImGui::EndChild();
    ImGui::TextDisabled("ticked: the picture prints on it; a tick changed is written as cut / keep (with the joints under it)");
}

void prop_shirt_panel(f32 w)
{
    DecalBox &b = PU.sh.box;
    ImGui::TextWrapped("%s", PU.build_log);
    ImGui::SeparatorText("box");
    bool commit = false;
    int side = b.side == '2' ? 2 : b.side == 'b' ? 1 : 0;
    if (ImGui::RadioButton("front", side == 0)) side = 0, commit = true;
    ImGui::SameLine();
    if (ImGui::RadioButton("back", side == 1)) side = 1, commit = true;
    ImGui::SameLine();
    if (ImGui::RadioButton("both", side == 2)) side = 2, commit = true;
    ImGui::SameLine();
    if (ImGui::Checkbox("no decal (skip)", &b.skip)) commit = true;
    if (commit) b.side = side == 2 ? '2' : side == 1 ? 'b' : 'f';
    for (int k = 0; k < 2; k++) {
        ImGui::PushID(k);
        f32 v[4];
        memcpy(v, b.box[k], sizeof v);
        ImGui::SetNextItemWidth(w - 110.0F);
        const f32 sp = PU.bind_ok ? (PU.bmax.y - PU.bmin.y) * 0.002F : 0.01F;
        if (ImGui::DragFloat4(k ? "back" : "front", v, sp, -1e6F, 1e6F, "%.2f")) prop_box_set(k, v);
        if (ImGui::IsItemDeactivatedAfterEdit()) commit = true;
        ImGui::SameLine();
        if (ImGui::SmallButton("clear")) b.has[k] = false, memset(b.box[k], 0, sizeof b.box[k]), commit = true;
        ImGui::PopID();
    }
    if (ImGui::Button("draw the front box (T pose, front)")) PU.pose = PP_T, PU.snap = SNAP_FRONT;
    ImGui::SameLine();
    if (ImGui::Button("the back box")) PU.pose = PP_T, PU.snap = SNAP_BACK;
    ImGui::TextDisabled("in the front or back view at the T pose: drag on the body for a box, its corners and edges to resize");
    if (commit) prop_shirt_changed(true), prop_undo_push();
    ImGui::SeparatorText("joints kept out of the projection");
    prop_joints_panel();
    ImGui::SeparatorText("picture");
    prop_picture_panel(w - 20.0F);
}

// --- the suit ------------------------------------------------------------------------------------------------------------------
// The DOWNWARD SPIRAL theme's suit ([[props]] kind = "suit", set = "business", with the glasses): per fighter and costume the entry of
// data/suits/<game>.toml (the regions as a joint tree, the hidden and bare draws, the cuts, the skirt, the shell's push and smoothing, the
// details' frames), the set of sets.toml (its colour, a picture per slot: global) and sets.toml's [tuning] (the global knobs). The suit
// tab's machinery (skinsuit.inc: suit_classify, suit_regions) makes the regions bake of the edits into a scratch file the edited build
// reads (suitdraw_edit_suit); the saved build reads the files and the cache's bake as a match does. Saved by suitedit.c, which rewrites
// only the lines that change.

const char *prop_suit_bake_scratch()
{
    static char p[900];
    if (!prop_cache_dir()[0]) return "";
    snprintf(p, sizeof p, "%s/suit_edit.bin", prop_cache_dir());
    return p;
}

void prop_sets_path(char *p, size_t n) { snprintf(p, n, "%s/sets.toml", suit_dir()); }

// The game's <game>.toml as text: copy to all costumes puts its blocks there until the save writes it.
SuitText *prop_suit_text()
{
    if (PU.st && !strcmp(PU.st_game, S.be->game)) return PU.st;
    suittext_free(PU.st);
    char p[760];
    suit_file_path(p, sizeof p, S.be->game);
    PU.st = suittext_load(p);
    snprintf(PU.st_game, sizeof PU.st_game, "%s", S.be->game);
    PU.st_dirty = false;
    return PU.st;
}

// The set the suit is previewed in: --suit-set, else the DOWNWARD SPIRAL theme's, else business. Its sets.toml and [tuning] once.
void prop_suit_sets_load(bool again)
{
    if (PU.xsets_loaded && !again) return;
    PU.xsets_loaded = true;
    char p[760];
    prop_sets_path(p, sizeof p);
    suit_sets_load(&PU.xsets, p);
    char want[32] = "business";
    if (S.args.suit_set && S.args.suit_set[0]) snprintf(want, sizeof want, "%s", S.args.suit_set);
    else if (!again) {
        char td[600], dir[700];
        snprintf(dir, sizeof dir, "%s/downward_spiral_dmca", theme_sample_dir(td, sizeof td));
        Theme *t = (Theme *)calloc(1, sizeof *t);
        char err[256] = "";
        if (theme_load(t, dir, err, sizeof err) == 0)
            for (s32 i = 0; i < t->def.nprops; i++) {
                bool suit = false;
                const char *set = NULL;
                for (s32 k = 0; k < t->def.props[i].n; k++) {
                    suit |= !strcmp(t->def.props[i].kv[k].key, "kind") && !strcmp(t->def.props[i].kv[k].value, "suit");
                    if (!strcmp(t->def.props[i].kv[k].key, "set")) set = t->def.props[i].kv[k].value;
                }
                if (suit && set) snprintf(want, sizeof want, "%s", set);
            }
        free(t);
    } else {
        snprintf(want, sizeof want, "%s", PU.xset.name);
    }
    const SuitSet *s = suit_sets_find(&PU.xsets, want);
    PU.xset = s ? *s : PU.xsets.set[0];
    PU.xset_saved = PU.xset;
    PU.xtune = PU.xtune_saved = PU.xsets.tuning;
    // the detail pictures to pick from
    PU.details.clear();
    char dd[800];
    snprintf(dd, sizeof dd, "%s/details", suit_dir());
    if (DIR *d = opendir(dd)) {
        while (struct dirent *de = readdir(d)) {
            const size_t l = strlen(de->d_name);
            if (l > 4 && !strcasecmp(de->d_name + l - 4, ".png") && strncmp(de->d_name, "template_", 9)) PU.details.push_back(de->d_name);
        }
        closedir(d);
        std::sort(PU.details.begin(), PU.details.end());
    }
}

// Another set picked to preview: the file's values of it (the edits of the one left go with it unless saved).
void prop_suit_pick_set(const char *name)
{
    const SuitSet *s = suit_sets_find(&PU.xsets, name);
    if (!s) return;
    PU.xset = PU.xset_saved = *s;
}

bool prop_suit_set_same(const SuitSet &a, const SuitSet &b) { return !memcmp(&a, &b, sizeof a); }
bool prop_suit_same(const PropSuit &a, const PropSuit &b) { return !memcmp(&a.e, &b.e, sizeof a.e) && a.own == b.own; }

// What the edits ask for: the regions made again (and their bake), then the build; a moment after the last change.
void prop_suit_changed(bool regions)
{
    PU.want_regions |= regions;
    PU.want_build = true, PU.build_at = SDL_GetTicks() / 1000.0 + 0.15;
}

void prop_suit_edit(bool regions)
{
    snprintf(PU.su.e.how, sizeof PU.su.e.how, "manual");
    prop_suit_changed(regions);
}

// The regions of the edited entry (skinsuit.inc suit_regions over the classes suit_classify made) and their bake, into the scratch file.
void prop_suit_regions()
{
    PU.want_regions = false;
    if (SU.nj <= 0) return;
    const s32 km = S.motion;
    const f32 kf = S.frame;
    SU.cur = PU.su.e;
    if (eye_pose(S.m.wait_motion, 0)) suit_regions(), suit_write_bake_only(prop_suit_bake_scratch());
    S.motion = km, S.frame = kf, S.sk_motion = -2;
}

// The skeleton's tree for the joints' list: depth, the vertices each joint leads (and under it), the body's extent at the wait pose.
void prop_suit_measure()
{
    const s32 nj = SU.nj;
    PU.jverts.assign((size_t)(nj > 0 ? nj : 1), 0), PU.jsub.assign((size_t)(nj > 0 ? nj : 1), 0), PU.jdepth.assign((size_t)(nj > 0 ? nj : 1), 0);
    PU.smin = v3(1e30F, 1e30F, 1e30F), PU.smax = v3(-1e30F, -1e30F, -1e30F);
    const s32 km = S.motion;
    const f32 kf = S.frame;
    if (nj <= 0 || !eye_pose(S.m.wait_motion, 0)) return;
    const RmModel *rm = S.m.rm;
    for (u32 pi = 0; pi < s_nparts; pi++) {
        const RmPart *pt = &rm->p[s_parts[pi]];
        for (u32 di = 0; di < pt->ndraws; di++) {
            const RmDraw *d = &rm->d[pt->first_draw + di];
            for (u32 i = 0; i < d->count; i++) {
                const RmVertex *vx = &rm->v[d->first + i];
                const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                PU.smin = v3(fminf(PU.smin.x, q[0]), fminf(PU.smin.y, q[1]), fminf(PU.smin.z, q[2]));
                PU.smax = v3(fmaxf(PU.smax.x, q[0]), fmaxf(PU.smax.y, q[1]), fmaxf(PU.smax.z, q[2]));
                u16 j[4];
                f32 w[4];
                if (vx->bone < s_npal && suit_slot_joints(vx->bone, j, w) > 0 && j[0] < nj) PU.jverts[j[0]]++;
            }
        }
    }
    for (s32 j = 0; j < nj; j++) {
        s32 d = 0;
        for (s32 p = SU.jparent[(size_t)j]; p >= 0 && p < nj && d < 256; p = SU.jparent[(size_t)p]) d++;
        PU.jdepth[(size_t)j] = d;
        for (s32 p = j, g = 0; p >= 0 && p < nj && g < 256; p = SU.jparent[(size_t)p], g++) PU.jsub[(size_t)p] += PU.jverts[(size_t)j];
    }
    S.motion = km, S.frame = kf, S.sk_motion = -2;
}

void prop_suit_log_setup()
{
    const SuitEntry &e = PU.su.e;
    prop_log("suit %s %s %s: %s %s, shirt %d pants %d none %d hide %d bare %d, cut %.3f %.3f, skirt %d keep_cloth %d, offset %.4f smooth %d, "
             "set %s #%02x%02x%02x, %s%s; %s",
             S.be->game, S.m.fighter, S.m.costume.label, e.how, e.body, (int)e.nshirt, (int)e.npants, (int)e.nnone, (int)e.nhide, (int)e.nbare,
             (double)e.cut_above, (double)e.cut_below, (int)e.skirt, (int)e.keep_cloth, (double)e.offset, (int)e.smooth, PU.xset.name, PU.xset.color[0],
             PU.xset.color[1], PU.xset.color[2], PU.su.own ? "the costume's own block" : "the fighter's block", PU.su_file ? "" : " (not in the file: made now)",
             PU.build_log);
    for (int s = 0; s < SUIT_DECALS; s++)
        if (e.decal[s][2] != 0.0F)
            prop_log("suit %s %s %s: %s [%.3f %.3f %.3f]", S.be->game, S.m.fighter, S.m.costume.label, kSuitDecalName[s], (double)e.decal[s][0],
                     (double)e.decal[s][1], (double)e.decal[s][2]);
}

void prop_suit_setup()
{
    prop_suit_sets_load(false);
    prop_ensure_bake(false);   // (the match's bake for the saved: made from the file when the costume has none)
    const s32 km = S.motion;
    const f32 kf = S.frame;
    suit_model_changed();
    if (!suit_classify(false)) {
        snprintf(PU.msg, sizeof PU.msg, "no skeleton for %s (the game's studio backend gives none)", S.m.fighter);
        suit_entry_clear(&PU.su.e);
        PU.su.own = false, PU.su_file = false;
    } else {
        PU.su.e = SU.cur;
        PU.su.own = SU.cost_override;
        PU.su_file = SU.cur_from_file;
        snprintf(PU.su_note, sizeof PU.su_note, "%s", SU.note);
    }
    S.motion = km, S.frame = kf, S.sk_motion = -2;
    PU.su_saved = PU.su;
    prop_suit_measure();
    PU.want_regions = true;
    PU.cdrag = PU.xdrag = -1;
    prop_build(true);
    prop_suit_log_setup();
}

// The builds: the edited (its entry, its regions' scratch bake, the set and knobs as edited, the regions coloured when asked) and the
// saved (the files and the cache's bake, as a match reads them; the set and knobs as saved).
void prop_suit_build(bool both)
{
    if (PU.want_regions) prop_suit_regions();
    for (int pass = both ? 0 : 1; pass < 2; pass++) {
        SuitDrawn *&d = pass ? PU.sd : PU.sd_saved;
        if (d) suitdraw_release(d), d = NULL;
        if (pass) suitdraw_edit_suit(S.be->game, S.m.fighter, S.m.costume.slot, &PU.su.e, prop_suit_bake_scratch(), &PU.xset, &PU.xtune, PU.colorize);
        else suitdraw_edit_suit(S.be->game, S.m.fighter, S.m.costume.slot, &PU.su_saved.e, NULL, &PU.xset_saved, &PU.xtune_saved, false);
        d = suitdraw_build_own(S.be, S.m.fighter, S.m.costume.slot);
    }
    suitdraw_edit_suit(NULL, NULL, 0, NULL, NULL, NULL, NULL, false);
    snprintf(PU.build_log, sizeof PU.build_log, "%s", suitdraw_log(PU.sd));
    PU.have_frames = suitdraw_suit_frames(PU.sd, PU.frames, &PU.ref_floor, &PU.ref_h);
}

bool prop_suit_dirty()
{
    return !prop_suit_same(PU.su, PU.su_saved) || !prop_suit_set_same(PU.xset, PU.xset_saved) || memcmp(&PU.xtune, &PU.xtune_saved, sizeof PU.xtune) != 0 ||
           PU.st_dirty;
}

// The fighter's block's tweaks (the numbers and switches, not the regions: another costume's model has other joints) into this costume.
void prop_suit_tweaks_copy(SuitEntry &to, const SuitEntry &from)
{
    to.offset = from.offset, to.smooth = from.smooth, to.cut_above = from.cut_above, to.cut_below = from.cut_below;
    to.skirt = from.skirt, to.keep_cloth = from.keep_cloth;
    memcpy(to.decal, from.decal, sizeof to.decal);
}

void prop_suit_from_c0()
{
    SuitEntry base;
    if (!suittext_entry(prop_suit_text(), S.m.fighter, NULL, &base)) {
        snprintf(PU.msg, sizeof PU.msg, "the fighter has no block in %s.toml", S.be->game);
        return;
    }
    prop_suit_tweaks_copy(PU.su.e, base);
    prop_suit_edit(true);
    snprintf(PU.msg, sizeof PU.msg, "costume 0's tweaks (the fighter's block) copied in; its regions kept (save to write it)");
}

// This costume's tweaks onto every costume: the fighter's block takes them, the costume blocks drop their own so they inherit them (their
// regions and hidden draws kept: another model's); the skirt and keep_cloth, which a costume block never inherits, set on each. Written
// into the game's file with the next save.
void prop_suit_to_all()
{
    SuitText *t = prop_suit_text();
    SuitEntry base, nb;
    const bool hb = suittext_entry(t, S.m.fighter, NULL, &base);
    nb = hb ? base : PU.su.e;
    prop_suit_tweaks_copy(nb, PU.su.e);
    snprintf(nb.how, sizeof nb.how, "manual");
    suittext_put_entry(t, S.m.fighter, NULL, hb ? &base : NULL, &nb, NULL);
    s32 n = 0;
    for (const PropCostume &c : prop_fighter(S.m.fighter).cos) {
        char k[16];
        eye_costume_key(c.label, k, sizeof k);
        SuitEntry ce;
        if (!suittext_entry(t, S.m.fighter, k, &ce)) continue;
        SuitEntry c2 = ce;
        c2.offset = 0.0F, c2.smooth = -1, c2.cut_above = c2.cut_below = 0.0F;
        for (int s = 0; s < SUIT_DECALS; s++) c2.decal[s][0] = c2.decal[s][1] = c2.decal[s][2] = 0.0F;
        c2.skirt = PU.su.e.skirt, c2.keep_cloth = PU.su.e.keep_cloth;
        suittext_put_entry(t, S.m.fighter, k, &ce, &c2, NULL);
        n++;
        // a block left saying nothing the fighter's doesn't (its how aside): taken out, the costume takes the fighter's block
        SuitEntry rc, rf;
        bool same = suittext_resolve(t, S.m.fighter, k, &rc, NULL) && suittext_resolve(t, S.m.fighter, NULL, &rf, NULL);
        for (int q = 0; same && q < SUIT_ENTRY_KEYS; q++) {
            char a[1024], b[1024];
            if (!strcmp(kSuitEntryKey[q], "how")) continue;
            suit_entry_line(&rc, false, kSuitEntryKey[q], a, sizeof a);
            suit_entry_line(&rf, false, kSuitEntryKey[q], b, sizeof b);
            same = !strcmp(a, b);
        }
        if (same) {
            char ck[96];
            snprintf(ck, sizeof ck, "%s.%s", S.m.fighter, k);
            suittext_remove(t, ck);
            char mine[16];
            eye_costume_key(S.m.costume.label, mine, sizeof mine);
            if (!strcmp(mine, k)) PU.su.own = false;
        }
    }
    PU.st_dirty = true;
    snprintf(PU.msg, sizeof PU.msg, "the tweaks go on every costume (%d with blocks of their own inherit them): save to write it", (int)n);
}

void prop_suit_reset_auto()
{
    const s32 km = S.motion;
    const f32 kf = S.frame;
    const bool own = PU.su.own;
    if (suit_classify(true)) {
        PU.su.e = SU.cur;
        snprintf(PU.su.e.how, sizeof PU.su.e.how, "auto");
        snprintf(PU.su_note, sizeof PU.su_note, "%s", SU.note);
        snprintf(PU.msg, sizeof PU.msg, "the batch's automatic entry for this costume, no tweaks (save to write it)");
    }
    PU.su.own = own;
    S.motion = km, S.frame = kf, S.sk_motion = -2;
    prop_suit_changed(true);
}

// A joint's region in the lists: -1 not listed (the nearest listed joint above it decides), else SUIT_R_*.
s32 prop_suit_listed(const SuitEntry &e, const char *nm)
{
    for (s32 i = 0; i < e.nnone; i++)
        if (!strcmp(e.none[i], nm)) return SUIT_R_NONE;
    for (s32 i = 0; i < e.nshirt; i++)
        if (!strcmp(e.shirt[i], nm)) return SUIT_R_SHIRT;
    for (s32 i = 0; i < e.npants; i++)
        if (!strcmp(e.pants[i], nm)) return SUIT_R_PANTS;
    return -1;
}

void prop_list_drop(char (*l)[32], s32 *n, const char *x)
{
    s32 o = 0;
    for (s32 q = 0; q < *n; q++)
        if (strcmp(l[q], x)) memmove(l[o++], l[q], 32);
    *n = o;
}

// The joint's region set: taken out of the three lists, then put in the one picked (-1: none of them, the joint above decides).
void prop_suit_set_region(const char *nm, s32 r)
{
    SuitEntry &e = PU.su.e;
    prop_list_drop(e.shirt, &e.nshirt, nm), prop_list_drop(e.pants, &e.npants, nm), prop_list_drop(e.none, &e.nnone, nm);
    if (r == SUIT_R_SHIRT && e.nshirt < SUIT_LIST) snprintf(e.shirt[e.nshirt++], 32, "%s", nm);
    if (r == SUIT_R_PANTS && e.npants < SUIT_LIST) snprintf(e.pants[e.npants++], 32, "%s", nm);
    if (r == SUIT_R_NONE && e.nnone < SUIT_LIST) snprintf(e.none[e.nnone++], 32, "%s", nm);
    prop_suit_edit(true);
}

bool prop_name_in(const char (*l)[SUIT_NAME], s32 n, const char *x)
{
    for (s32 i = 0; i < n; i++)
        if (!strcmp(l[i], x)) return true;
    return false;
}

void prop_name_set(char (*l)[SUIT_NAME], s32 *n, const char *x, bool on)
{
    s32 o = 0;
    for (s32 i = 0; i < *n; i++)
        if (strcmp(l[i], x)) memmove(l[o++], l[i], SUIT_NAME);
    *n = o;
    if (on && *n < SUIT_LIST) snprintf(l[(*n)++], SUIT_NAME, "%s", x);
}

const ImU32 kPropRegionCol[SUIT_REGIONS] = { IM_COL32(120, 120, 128, 255), IM_COL32(90, 150, 255, 255), IM_COL32(90, 220, 120, 255) };

// The joints as a tree: each one's region (the colour) and a picker; the joints that lead no vertices (nor any under them) left out.
void prop_suit_joints_panel()
{
    const s32 nj = SU.nj;
    if (nj <= 0) {
        ImGui::TextDisabled("(no skeleton)");
        return;
    }
    SuitEntry &e = PU.su.e;
    std::vector<u8> reg((size_t)nj, 0);
    suit_joint_regions(&e, suit_names(), SU.jparent.data(), nj, reg.data());
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##jf", "filter the joints", PU.jfilter, sizeof PU.jfilter);
    ImGui::BeginChild("suitjoints", ImVec2(0, 260), ImGuiChildFlags_Borders);
    static const char *const kPick[4] = { "(above's)", "shirt", "pants", "none" };
    ImDrawList *dl = ImGui::GetWindowDrawList();
    for (s32 j = 0; j < nj; j++) {
        const char *nm = suit_names()[j];
        if ((size_t)j >= PU.jsub.size() || (!PU.jsub[(size_t)j] && prop_suit_listed(e, nm) < 0)) continue;
        if (PU.jfilter[0] && !icontains(nm, PU.jfilter)) continue;
        ImGui::PushID(j);
        const s32 listed = prop_suit_listed(e, nm);
        const f32 ind = (f32)std::min(PU.jdepth[(size_t)j], 24) * 8.0F;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        dl->AddRectFilled(ImVec2(p.x + ind, p.y + 4), ImVec2(p.x + ind + 10, p.y + 14), kPropRegionCol[reg[(size_t)j] < SUIT_REGIONS ? reg[(size_t)j] : 0]);
        ImGui::Dummy(ImVec2(ind + 14, 16));
        ImGui::SameLine();
        if (listed >= 0) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.85F, 0.3F, 1));
        ImGui::Text("%s", nm);
        if (listed >= 0) ImGui::PopStyleColor();
        ImGui::SameLine(std::max(ind + 150.0F, 190.0F));
        s32 pick = listed < 0 ? 0 : listed == SUIT_R_SHIRT ? 1 : listed == SUIT_R_PANTS ? 2 : 3;
        ImGui::SetNextItemWidth(90);
        if (ImGui::Combo("##r", &pick, kPick, 4)) prop_suit_set_region(nm, pick == 0 ? -1 : pick == 1 ? SUIT_R_SHIRT : pick == 2 ? SUIT_R_PANTS : SUIT_R_NONE), prop_undo_push();
        ImGui::SameLine();
        ImGui::TextDisabled("%s, %u verts", kSuitClassName[SU.jcls[(size_t)j] < SUIT_CLASSES ? SU.jcls[(size_t)j] : 0], PU.jverts[(size_t)j]);
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::TextDisabled("a joint's region is the nearest one picked at or above it (yellow: picked here); blue shirt, green pants, grey none");
}

// The draws: hidden while suited (the cloth), bare (drawn, never shelled: a shield on the body's joints), as the suit tab lists them.
void prop_suit_draws_panel()
{
    SuitEntry &e = PU.su.e;
    const RmModel *rm = S.m.rm;
    if (!rm) return;
    ImGui::BeginChild("suitdraws", ImVec2(0, 170), ImGuiChildFlags_Borders);
    std::vector<std::string> seen;
    for (u32 dn = 0; dn < rm->nd; dn++) {
        if (SU.dhide.size() > dn && (SU.dhide[dn] & 2)) continue;   // (a shadow)
        char nm[SUIT_NAME];
        suit_draw_name(dn, nm, sizeof nm);
        if (std::find(seen.begin(), seen.end(), std::string(nm)) != seen.end()) continue;
        seen.push_back(nm);
        ImGui::PushID((int)dn);
        bool h = prop_name_in(e.hide, e.nhide, nm), b = prop_name_in(e.bare, e.nbare, nm);
        if (ImGui::Checkbox("hide", &h)) prop_name_set(e.hide, &e.nhide, nm, h), prop_suit_edit(true), prop_undo_push();
        ImGui::SameLine();
        if (ImGui::Checkbox("bare", &b)) prop_name_set(e.bare, &e.nbare, nm, b), prop_suit_edit(true), prop_undo_push();
        ImGui::SameLine();
        ImGui::TextUnformatted(nm);
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::TextDisabled("hide: taken off while suited (capes, a dress); bare: drawn as it is, never shelled (a shield held on the body)");
}

void prop_suit_set_panel()
{
    SuitSet &s = PU.xset;
    ImGui::SetNextItemWidth(160);
    if (ImGui::BeginCombo("set", s.name)) {
        for (s32 i = 0; i < PU.xsets.n; i++)
            if (ImGui::Selectable(PU.xsets.set[i].name, !strcmp(PU.xsets.set[i].name, s.name)) && strcmp(PU.xsets.set[i].name, s.name))
                prop_suit_pick_set(PU.xsets.set[i].name), prop_suit_changed(false), prop_undo_push();
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("(the preview's; a theme picks its own: DOWNWARD SPIRAL's is business)");
    f32 c[3] = { s.color[0] / 255.0F, s.color[1] / 255.0F, s.color[2] / 255.0F };
    if (ImGui::ColorEdit3("colour", c, ImGuiColorEditFlags_DisplayHex)) {
        for (int k = 0; k < 3; k++) s.color[k] = (u8)lrintf(fminf(fmaxf(c[k], 0.0F), 1.0F) * 255.0F);
        prop_suit_changed(false);
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) prop_undo_push();
    for (int k = 0; k < SUIT_DECALS; k++) {
        ImGui::PushID(k);
        ImGui::SetNextItemWidth(200);
        if (ImGui::BeginCombo(kSuitDecalName[k], s.file[k][0] ? s.file[k] : "(none)")) {
            if (ImGui::Selectable("(none)", !s.file[k][0])) s.file[k][0] = 0, prop_suit_changed(false), prop_undo_push();
            for (const std::string &f : PU.details)
                if (ImGui::Selectable(f.c_str(), f == s.file[k])) snprintf(s.file[k], sizeof s.file[k], "%s", f.c_str()), prop_suit_changed(false), prop_undo_push();
            ImGui::EndCombo();
        }
        ImGui::PopID();
    }
    ImGui::TextColored(ImVec4(1, 0.75F, 0.3F, 1), "a set edit is global: every fighter wearing \"%s\" changes (sets.toml)", s.name);
}

void prop_suit_tuning_panel()
{
    static const char *const kLabel[SUIT_TUNING_KEYS] = { "default offset (x height)", "default smoothing", "cover lift (x offset)", "skirt length",
                                                          "skirt flare (deg)", "skirt gravity", "skirt damping", "skirt stiffness" };
    static const f32 kLo[SUIT_TUNING_KEYS] = { 0.002F, 0, 0.0F, 0.2F, 0.0F, 0.0005F, 0.5F, 0.005F };
    static const f32 kHi[SUIT_TUNING_KEYS] = { 0.05F, 16, 0.3F, 1.2F, 60.0F, 0.02F, 0.99F, 0.5F };
    for (int k = 0; k < SUIT_TUNING_KEYS; k++) {
        ImGui::PushID(k);
        f32 v = suit_tuning_get(&PU.xtune, k);
        ImGui::SetNextItemWidth(-200);
        bool ch;
        if (k == 1) {
            s32 iv = (s32)v;
            ch = ImGui::SliderInt(kLabel[k], &iv, (int)kLo[k], (int)kHi[k]);
            v = (f32)iv;
        } else {
            ch = ImGui::SliderFloat(kLabel[k], &v, kLo[k], kHi[k], k == 4 ? "%.1f" : "%.4f");
        }
        if (ch) suit_tuning_put(&PU.xtune, k, v), prop_suit_changed(false);
        if (ImGui::IsItemDeactivatedAfterEdit()) prop_undo_push();
        ImGui::SameLine();
        if (ImGui::SmallButton("default")) suit_tuning_put(&PU.xtune, k, suit_tuning_get(&kSuitTuningDefault, k)), prop_suit_changed(false), prop_undo_push();
        ImGui::PopID();
    }
    ImGui::TextColored(ImVec4(1, 0.75F, 0.3F, 1), "global: every suit in every match (sets.toml [tuning]); the skirt's on Peach, Zelda, ...");
}

void prop_suit_panel(f32 w)
{
    (void)w;
    SuitEntry &e = PU.su.e;
    ImGui::TextWrapped("%s", PU.build_log);
    if (PU.su_note[0]) ImGui::TextDisabled("%s", PU.su_note);
    ImGui::Checkbox("regions coloured", &PU.colorize) ? prop_suit_changed(false) : (void)0;
    ImGui::SameLine();
    ImGui::TextDisabled("%s: %s", e.how, !strcmp(e.how, "manual") ? "the batch leaves it" : "the batch may redo it");
    ImGui::SeparatorText("the set (global)");
    prop_suit_set_panel();
    ImGui::SeparatorText("this fighter");
    ImGui::TextDisabled("%s", PU.su.own ? "editing this costume's own block" : S.cur_cos > 0 ? "editing the fighter's block (every costume without its own)" : "editing the fighter's block");
    bool commit = false;
    if (S.cur_cos > 0) {
        if (ImGui::Checkbox("this costume's own block", &PU.su.own)) commit = true;
        ImGui::SameLine();
        if (ImGui::Button("copy from costume 0")) prop_suit_from_c0(), commit = true;
    }
    if (ImGui::Button("copy to all costumes")) prop_suit_to_all(), commit = true;
    ImGui::SameLine();
    if (ImGui::Button("reset to auto")) prop_suit_reset_auto(), commit = true;
    const char *bodies[] = { "humanoid", "band", "none" };
    s32 bi = !strcmp(e.body, "band") ? 1 : !strcmp(e.body, "none") ? 2 : 0;
    ImGui::SetNextItemWidth(140);
    if (ImGui::Combo("body", &bi, bodies, 3)) snprintf(e.body, sizeof e.body, "%s", bodies[bi]), prop_suit_edit(true), commit = true;
    ImGui::SameLine();
    if (ImGui::Checkbox("skirt", &e.skirt)) prop_suit_edit(true), commit = true;
    ImGui::SameLine();
    if (ImGui::Checkbox("keep cloth", &e.keep_cloth)) prop_suit_edit(true), commit = true;
    f32 off = e.offset > 0 ? e.offset : PU.xtune.offset;
    ImGui::SetNextItemWidth(-140);
    if (ImGui::SliderFloat("offset", &off, 0.002F, 0.05F, "%.4f")) e.offset = off, prop_suit_edit(false);
    commit |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SameLine();
    if (ImGui::SmallButton("default##o")) e.offset = 0, prop_suit_edit(false), commit = true;
    s32 sm = e.smooth >= 0 ? e.smooth : PU.xtune.smooth;
    ImGui::SetNextItemWidth(-140);
    if (ImGui::SliderInt("smoothing", &sm, 0, 16)) e.smooth = sm, prop_suit_edit(false);
    commit |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SameLine();
    if (ImGui::SmallButton("default##s")) e.smooth = -1, prop_suit_edit(false), commit = true;
    ImGui::SetNextItemWidth(-140);
    if (ImGui::SliderFloat("cut above", &e.cut_above, 0.0F, 1.0F, "%.3f")) prop_suit_edit(true);
    commit |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SetNextItemWidth(-140);
    if (ImGui::SliderFloat("cut below", &e.cut_below, 0.0F, 1.0F, "%.3f")) prop_suit_edit(true);
    commit |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::TextDisabled("cuts: fractions of the height at the wait pose (0: none), the planes in the view (drag their squares)");
    ImGui::SeparatorText("the details' frames");
    for (int s = 0; s < SUIT_DECALS; s++) {
        ImGui::PushID(s);
        f32 t[3] = { e.decal[s][0], e.decal[s][1], e.decal[s][2] != 0.0F ? e.decal[s][2] : 1.0F };
        ImGui::SetNextItemWidth(-190);
        if (ImGui::DragFloat3(kSuitDecalName[s], t, 0.005F, -2.0F, 4.0F, "%.3f")) memcpy(e.decal[s], t, sizeof t), prop_suit_edit(false);
        commit |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SameLine();
        if (ImGui::SmallButton("reset")) memset(e.decal[s], 0, sizeof e.decal[s]), prop_suit_edit(false), commit = true;
        ImGui::PopID();
    }
    ImGui::TextDisabled("x, y (in the frame's size, y up), scale; in the view at the wait pose: drag a frame's dot, shift-drag scales it");
    ImGui::SeparatorText("regions");
    prop_suit_joints_panel();
    ImGui::SeparatorText("draws");
    prop_suit_draws_panel();
    ImGui::SeparatorText("global knobs (sets.toml)");
    prop_suit_tuning_panel();
    if (commit) prop_undo_push();
}

// Saved: the entry into its block of <game>.toml (the lines that change; a new block after the fighter's; this costume's own block taken
// out when it no longer has one), the set and [tuning] into sets.toml when edited; then what the match needs (the regions bake again, from
// the file) and the builds again.
void prop_suit_save()
{
    SuitText *t = prop_suit_text();
    char key[16], ck[96];
    eye_costume_key(S.m.costume.label, key, sizeof key);
    const bool own = PU.su.own && S.cur_cos > 0;
    snprintf(ck, sizeof ck, "%s.%s", S.m.fighter, key);
    bool ok = true, sets_ok = true;
    if (!prop_suit_same(PU.su, PU.su_saved) || PU.st_dirty || !PU.su_file) {
        SuitEntry was, base;
        const bool have_base = suittext_entry(t, S.m.fighter, NULL, &base);
        if (own ? suittext_has(t, ck) : have_base) {
            if (own) suittext_resolve(t, S.m.fighter, key, &was, NULL);
            else was = base;
            suittext_put_entry(t, S.m.fighter, own ? key : NULL, &was, &PU.su.e, NULL);
        } else {
            SuitEntry res;
            const bool have_res = have_base && suittext_resolve(t, S.m.fighter, NULL, &res, NULL);
            suittext_put_entry(t, S.m.fighter, own ? key : NULL, NULL, &PU.su.e, have_res ? &res : NULL);
        }
        if (!own && S.cur_cos > 0 && suittext_has(t, ck)) suittext_remove(t, ck);   // (this costume takes the fighter's block again)
        char p[760];
        suit_file_path(p, sizeof p, S.be->game);
        ok = suittext_save(t, p);
        PU.st_dirty = false;
        suitfile_free(SU.file), SU.file = NULL, SU.file_game[0] = 0;   // (the suit tab's copy, the list's marks: read again)
    }
    if (!prop_suit_set_same(PU.xset, PU.xset_saved) || memcmp(&PU.xtune, &PU.xtune_saved, sizeof PU.xtune)) {
        char p[760];
        prop_sets_path(p, sizeof p);
        SuitText *ss = suittext_load(p);
        if (!prop_suit_set_same(PU.xset, PU.xset_saved)) suittext_put_set(ss, &PU.xset_saved, &PU.xset);
        if (memcmp(&PU.xtune, &PU.xtune_saved, sizeof PU.xtune)) suittext_put_tuning(ss, &PU.xtune_saved, &PU.xtune);
        sets_ok = suittext_save(ss, p);
        suittext_free(ss);
        prop_suit_sets_load(true);
        SU.sets_loaded = false;   // (the suit tab's copy)
    }
    char path[760];
    suit_file_path(path, sizeof path, S.be->game);
    snprintf(PU.msg, sizeof PU.msg, "%s %s%s%s%s", ok ? "saved" : "couldn't write", path, own ? " [" : "", own ? ck : "", own ? "]" : "");
    if (!sets_ok) snprintf(PU.msg + strlen(PU.msg), sizeof PU.msg - strlen(PU.msg), " (couldn't write sets.toml)");
    PU.su_saved = PU.su, PU.su_file = true;
    PU.xset_saved = PU.xset, PU.xtune_saved = PU.xtune;
    prop_ensure_bake(true);   // (the cache's bake from the file now: suit_setup)
    prop_build(true);
}

// $SM_PROP_EDIT's suit commands (prop_script).
void prop_suit_script(const std::string &k, const std::string &v)
{
    SuitEntry &e = PU.su.e;
    const size_t colon = v.find(':');
    const std::string a = v.substr(0, colon), b = colon == std::string::npos ? "" : v.substr(colon + 1);
    f32 n[3] = { 0, 0, 1 };
    const int nn = sscanf(v.c_str(), "%f,%f,%f", &n[0], &n[1], &n[2]);
    if (k == "region" && colon != std::string::npos)
        prop_suit_set_region(a.c_str(), b == "shirt" ? SUIT_R_SHIRT : b == "pants" ? SUIT_R_PANTS : b == "none" ? SUIT_R_NONE : -1);
    else if (k == "hide" || k == "unhide") prop_name_set(e.hide, &e.nhide, v.c_str(), k == "hide"), prop_suit_edit(true);
    else if (k == "bare" || k == "unbare") prop_name_set(e.bare, &e.nbare, v.c_str(), k == "bare"), prop_suit_edit(true);
    else if (k == "body") snprintf(e.body, sizeof e.body, "%s", v.c_str()), prop_suit_edit(true);
    else if (k == "skirt") e.skirt = atoi(v.c_str()) != 0, prop_suit_edit(true);
    else if (k == "keep_cloth") e.keep_cloth = atoi(v.c_str()) != 0, prop_suit_edit(true);
    else if (k == "cut_above") e.cut_above = (f32)atof(v.c_str()), prop_suit_edit(true);
    else if (k == "cut_below") e.cut_below = (f32)atof(v.c_str()), prop_suit_edit(true);
    else if (k == "offset") e.offset = (f32)atof(v.c_str()), prop_suit_edit(false);
    else if (k == "smooth") e.smooth = atoi(v.c_str()), prop_suit_edit(false);
    else if (k == "own") PU.su.own = atoi(v.c_str()) != 0 && S.cur_cos > 0;
    else if (k == "from0") prop_suit_from_c0();
    else if (k == "toall") prop_suit_to_all();
    else if (k == "reset") prop_suit_reset_auto();
    else if (k == "colorize") PU.colorize = atoi(v.c_str()) != 0, prop_suit_changed(false);
    else if (k == "set") prop_suit_pick_set(v.c_str()), prop_suit_changed(false);
    else if (k == "setcolor") {
        unsigned r, g, bl;
        if (v.size() == 7 && v[0] == '#' && sscanf(v.c_str() + 1, "%02x%02x%02x", &r, &g, &bl) == 3)
            PU.xset.color[0] = (u8)r, PU.xset.color[1] = (u8)g, PU.xset.color[2] = (u8)bl, prop_suit_changed(false);
    } else if (k == "setslot") {
        for (int s = 0; s < SUIT_DECALS; s++)
            if (a == kSuitDecalName[s]) snprintf(PU.xset.file[s], sizeof PU.xset.file[s], "%s", b.c_str()), prop_suit_changed(false);
    } else if (k == "tune") {
        for (int q = 0; q < SUIT_TUNING_KEYS; q++)
            if (a == kSuitTuningKey[q]) suit_tuning_put(&PU.xtune, q, (f32)atof(b.c_str())), prop_suit_changed(false);
    } else {
        for (int s = 0; s < SUIT_DECALS; s++)
            if (k == kSuitDecalName[s] && nn >= 2) e.decal[s][0] = n[0], e.decal[s][1] = n[1], e.decal[s][2] = nn >= 3 && n[2] != 0.0F ? n[2] : 1.0F, prop_suit_edit(false);
    }
}

// In the view: the cut planes (at the wait pose's heights, a square to drag up and down) and the details' frames (at the wait pose's
// frame 0, as built; a dot to drag: x, y; shift: the scale).
f32 prop_px_world(const Cam &c, ImVec2 size, V3 at)
{
    const f32 depth = fmaxf(dot(sub(at, c.eye), c.fwd), 1e-3F);
    return 2.0F * depth * tanf(S.fov * 0.5F * 3.14159265F / 180.0F) / size.y;
}

bool prop_suit_overlay(ImDrawList *dl, ImVec2 p0, ImVec2 size, const Cam &c, bool hov)
{
    if (PU.theme != PROP_SUIT || PU.ab || SU.nj <= 0 || PU.smax.x < PU.smin.x) return false;
    SuitEntry &e = PU.su.e;
    const ImVec2 m = ImGui::GetIO().MousePos;
    bool took = false;
    // the cuts
    const f32 mx = 0.12F * (PU.smax.x - PU.smin.x), mz = 0.12F * (PU.smax.z - PU.smin.z);
    for (int k = 0; k < 2; k++) {
        const f32 v = k ? e.cut_below : e.cut_above;
        if (v <= 0.0F && PU.cdrag != k) continue;
        const f32 y = SU.floor_y + v * SU.height;
        const V3 q[4] = { v3(PU.smin.x - mx, y, PU.smin.z - mz), v3(PU.smax.x + mx, y, PU.smin.z - mz), v3(PU.smax.x + mx, y, PU.smax.z + mz),
                          v3(PU.smin.x - mx, y, PU.smax.z + mz) };
        ImVec2 s[4];
        bool ok = true;
        for (int i = 0; i < 4 && ok; i++) ok = prop_proj(c, p0, size, q[i], &s[i]);
        if (!ok) continue;
        const ImU32 col = k ? IM_COL32(255, 120, 220, 230) : IM_COL32(255, 200, 60, 230);
        dl->AddQuadFilled(s[0], s[1], s[2], s[3], k ? IM_COL32(255, 120, 220, 40) : IM_COL32(255, 200, 60, 40));
        dl->AddQuad(s[0], s[1], s[2], s[3], col, 2.0F);
        ImVec2 h;
        if (!prop_proj(c, p0, size, v3(PU.smax.x + mx, y, 0.5F * (PU.smin.z + PU.smax.z)), &h)) continue;
        dl->AddRectFilled(ImVec2(h.x - 6, h.y - 6), ImVec2(h.x + 6, h.y + 6), col);
        dl->AddText(ImVec2(h.x + 9, h.y - 8), col, k ? "cut below" : "cut above");
        const bool near = fabsf(m.x - h.x) < 9 && fabsf(m.y - h.y) < 9;
        if (hov && near && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) PU.cdrag = k, PU.cdrag_v = v, PU.cdrag_m = m;
        if (PU.cdrag == k) {
            took = true;
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                const f32 kw = prop_px_world(c, size, v3(PU.smax.x, y, 0.0F));
                const f32 nv = fminf(fmaxf(PU.cdrag_v + (PU.cdrag_m.y - m.y) * kw / fmaxf(SU.height, 1e-6F), 0.0F), 1.0F);
                if (nv != v) (k ? e.cut_below : e.cut_above) = nv, snprintf(e.how, sizeof e.how, "manual");
            } else {
                PU.cdrag = -1, prop_suit_edit(true), prop_undo_push();
            }
        }
        took |= near;
    }
    // the details' frames
    if (!PU.have_frames || PU.pose != PP_WAIT || S.frame > 0.5F) return took;
    static const ImU32 kCol[SUIT_DECALS] = { IM_COL32(255, 210, 60, 255), IM_COL32(255, 120, 60, 255), IM_COL32(80, 230, 255, 255),
                                             IM_COL32(255, 90, 220, 255), IM_COL32(150, 255, 120, 255), IM_COL32(200, 200, 255, 255) };
    for (int s = 0; s < SUIT_DECALS; s++) {
        const SuitDecalFrame &f = PU.frames[s];
        if (!f.on) continue;
        V3 o = v3(f.o[0], f.o[1], f.o[2]), X = v3(f.x[0], f.x[1], f.x[2]), Y = v3(f.y[0], f.y[1], f.y[2]);
        V3 cen = f.cyl ? add(o, mul(norm(Y), f.h * 0.5F)) : add(o, mul(add(X, Y), 0.5F));
        f32 grow = 1.0F;
        if (PU.xdrag == s) {   // (dragged: drawn moved and scaled as it will be built)
            cen = add(cen, PU.xdrag_dw);
            grow = PU.xdrag_scale;
        }
        auto P = [&](V3 p) { return add(cen, mul(p, grow)); };
        if (!f.cyl) {
            const V3 h = mul(add(X, Y), 0.5F);
            const V3 q[4] = { P(mul(h, -1.0F)), P(sub(X, h)), P(h), P(sub(Y, h)) };
            ImVec2 sc[4];
            bool ok = true;
            for (int k = 0; k < 4 && ok; k++) ok = prop_proj(c, p0, size, q[k], &sc[k]);
            if (ok) dl->AddPolyline(sc, 4, kCol[s], ImDrawFlags_Closed, 2.0F);
        } else {
            const V3 ax = norm(Y), ref = norm(X), side = cross(ax, ref);
            const f32 rad = s == SUIT_D_CUFF ? 0.22F * f.w : f.w;   // (a cuff's w is the forearm's length: a ring about the wrist's size)
            for (int ring = 0; ring < 2; ring++) {
                ImVec2 pts[33];
                int n = 0;
                for (int k = 0; k <= 32; k++) {
                    const f32 a = 2.0F * 3.14159265F * (f32)k / 32.0F;
                    if (prop_proj(c, p0, size, P(add(mul(ax, (ring ? 0.5F : -0.5F) * f.h), add(mul(ref, cosf(a) * rad), mul(side, sinf(a) * rad)))), &pts[n])) n++;
                }
                if (n > 1) dl->AddPolyline(pts, n, kCol[s], 0, 1.5F);
            }
        }
        ImVec2 hc;
        if (!prop_proj(c, p0, size, cen, &hc)) continue;
        const bool near = fabsf(m.x - hc.x) < 9 && fabsf(m.y - hc.y) < 9;
        dl->AddCircleFilled(hc, near || PU.xdrag == s ? 7.0F : 5.0F, kCol[s]);
        if (near) ImGui::SetTooltip("%s: drag to move, shift-drag to scale", kSuitDecalName[s]);
        if (hov && near && PU.xdrag < 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            PU.xdrag = s, PU.xdrag_m = m, PU.xdrag_dw = v3(0, 0, 0), PU.xdrag_scale = 1.0F;
            memcpy(PU.xdrag_tw, e.decal[s], sizeof PU.xdrag_tw);
            if (PU.xdrag_tw[2] == 0.0F) PU.xdrag_tw[0] = PU.xdrag_tw[1] = 0.0F, PU.xdrag_tw[2] = 1.0F;
        }
        took |= near;
        if (PU.xdrag != s) continue;
        took = true;
        const ImVec2 d(m.x - PU.xdrag_m.x, m.y - PU.xdrag_m.y);
        const f32 kw = prop_px_world(c, size, cen);
        f32 tw[3];
        memcpy(tw, PU.xdrag_tw, sizeof tw);
        const f32 ts0 = tw[2];
        if (ImGui::GetIO().KeyShift) {
            PU.xdrag_dw = v3(0, 0, 0);
            tw[2] = fminf(fmaxf(ts0 * (1.0F - d.y * 0.005F), 0.1F), 4.0F);
            PU.xdrag_scale = tw[2] / ts0;
        } else {
            const V3 dw = add(mul(c.right, d.x * kw), mul(c.up, -d.y * kw));
            PU.xdrag_scale = 1.0F;
            if (!f.cyl) {   // (suit.c: the centre moved by x times the frame's untweaked width along the body's right, y times its height up)
                const f32 W0 = f.w / ts0, H0 = f.h / ts0;
                const f32 sgn = s == SUIT_D_SHIRT_BACK ? -1.0F : 1.0F;
                tw[0] += sgn * dot(dw, norm(X)) / fmaxf(W0, 1e-6F);
                tw[1] += dw.y / fmaxf(H0, 1e-6F);
                PU.xdrag_dw = add(mul(norm(X), dot(dw, norm(X))), v3(0, dw.y, 0));
            } else if (s == SUIT_D_BELT) {   // (the belt: up and down)
                tw[1] += dw.y / fmaxf(f.h / ts0, 1e-6F);
                PU.xdrag_dw = v3(0, dw.y, 0);
            } else {   // (a cuff: along the forearm, toward the elbow)
                const V3 ax = norm(Y);
                tw[1] -= dot(dw, ax) / fmaxf(f.h / ts0, 1e-6F);
                PU.xdrag_dw = mul(ax, dot(dw, ax));
            }
        }
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            memcpy(e.decal[s], tw, sizeof tw);
        } else {
            memcpy(e.decal[s], tw, sizeof tw);
            PU.xdrag = -1;
            prop_suit_edit(false), prop_undo_push();
        }
    }
    return took;
}

// --- the view ----------------------------------------------------------------------------------------------------------------

s32 prop_motion_for(s32 pose)
{
    static const char *const kRun[] = { "run", "Run", "dash", "Dash", NULL };
    static const char *const kSmash[] = { "attack_s4_s", "attack_hi4", "AttackS4S", "attack_s3_s", NULL };
    static const char *const kWin[] = { "win1", "win_1", "Win1", "win2", "win_2", "appeal_s", "appeal_s_r", NULL };
    switch (pose) {
    case PP_T: return STUDIO_MOTION_REST;
    case PP_WAIT: return S.m.wait_motion;
    case PP_RUN: return eye_find_motion(kRun);
    case PP_SMASH: return eye_find_motion(kSmash);
    case PP_WIN: return eye_find_motion(kWin);
    default: return PU.pose_motion;
    }
}

void prop_apply_pose()
{
    const s32 m = prop_motion_for(PU.pose);
    if (PU.pose != PU.pose_last || (PU.pose == PP_OTHER && m != PU.pose_last_m)) {
        S.motion = m >= 0 ? m : S.m.wait_motion, S.frame = 0, S.sk_motion = -2;
        if (PU.pose == PP_SMASH && S.motion >= 0 && S.motion != STUDIO_MOTION_REST) {
            if (!S.be->motion_ready(&S.m, S.motion)) {
                importer_lock(S.env.imp, S.be->lock_domain);
                S.be->motion_warm(&S.m, S.motion);
                importer_unlock(S.env.imp, S.be->lock_domain);
            }
            S.frame = floorf(S.be->motion_length(&S.m, S.motion) * 0.42F);
        }
        PU.pose_last = PU.pose, PU.pose_last_m = m;
    }
    // the theme's wide rule: the poses as its match draws them; the bind pose unstretched (the boxes are drawn on it)
    suitdraw_set_wide(PU.theme == PROP_SHIRT && PU.wide_view && PU.pose != PP_T ? PU.wide : 0);
}

// The snap views: front (the face's way for the glasses, the model's +z for the shirt), side, back; level.
void prop_apply_snap()
{
    // $SM_PROP_YAW=DEG (captures): the view turned DEG about the vertical from the model's +z, level, whatever the glasses' frame
    // says (a snap on the face's way hides a turned face); $SM_PROP_HEAD=1 with it: the head close-up at that yaw.
    if (const char *y = getenv("SM_PROP_YAW")) {
        S.yaw = (f32)atof(y) * 3.14159265F / 180.0F, S.pitch = 0.0F;
        V3 p, f;
        f32 w;
        if (getenv("SM_PROP_HEAD") && EU.cur_set && pose_now() && eye_world_frame(EU.cur, &p, &f, &w))
            S.target = p, S.dist = w * 5.5F / (2.0F * tanf(S.fov * 0.5F * 3.14159265F / 180.0F));
        return;
    }
    if (PU.snap == SNAP_FREE) return;
    if (PU.snap == SNAP_YAW) {
        S.yaw = PU.snap_yaw * 3.14159265F / 180.0F, S.pitch = PU.snap_pitch * 3.14159265F / 180.0F;
        V3 p, f;
        f32 w;
        if (PU.snap_head && EU.cur_set && pose_now() && eye_world_frame(EU.cur, &p, &f, &w))
            S.target = p, S.dist = w * 9.0F / (2.0F * tanf(S.fov * 0.5F * 3.14159265F / 180.0F));
        return;
    }
    f32 face = 0.0F;
    V3 p, f;
    f32 w;
    if (PU.theme == PROP_GLASSES && EU.cur_set && pose_now() && eye_world_frame(EU.cur, &p, &f, &w)) face = atan2f(f.x, f.z);
    S.yaw = face + (PU.snap == SNAP_SIDE ? 1.5707963F : PU.snap == SNAP_BACK ? 3.14159265F : 0.0F);
    S.pitch = 0.0F;
}

bool prop_proj(const Cam &c, ImVec2 p0, ImVec2 size, V3 p, ImVec2 *o)
{
    const f32 x = c.vp[0] * p.x + c.vp[4] * p.y + c.vp[8] * p.z + c.vp[12];
    const f32 y = c.vp[1] * p.x + c.vp[5] * p.y + c.vp[9] * p.z + c.vp[13];
    const f32 w = c.vp[3] * p.x + c.vp[7] * p.y + c.vp[11] * p.z + c.vp[15];
    if (w <= 1e-6F) return false;
    *o = ImVec2(p0.x + (x / w * 0.5F + 0.5F) * size.x, p0.y + (1.0F - (y / w * 0.5F + 0.5F)) * size.y);
    return true;
}

// The mouse's ray onto the plane z = zp (world): false when parallel.
bool prop_ray_z(const Cam &c, ImVec2 p0, ImVec2 size, ImVec2 m, f32 zp, V3 *out)
{
    const f32 nx = (m.x - p0.x) / size.x * 2.0F - 1.0F, ny = 1.0F - (m.y - p0.y) / size.y * 2.0F;
    const f32 t = tanf(S.fov * 0.5F * 3.14159265F / 180.0F);
    const V3 d = norm(add(c.fwd, add(mul(c.right, nx * t * c.aspect), mul(c.up, ny * t))));
    if (fabsf(d.z) < 1e-6F) return false;
    const f32 s = (zp - c.eye.z) / d.z;
    if (s <= 0) return false;
    *out = add(c.eye, mul(d, s));
    return true;
}

void prop_draw(const MeshView *v)
{
    mesh_set_recolor(NULL, 0);
    SuitDrawn *d = PU.theme != PROP_GLASSES && PU.ab && PU.sd_saved ? PU.sd_saved : PU.sd;
    if (PU.theme == PROP_GLASSES && PU.sd) suitdraw_glasses_set(PU.sd, PU.ab ? &PU.ga_saved : &EU.cur);
    // (the suit's skirt steps with the frame shown: a frame on steps it, another motion or a jump settles it from rest)
    const u32 tick = PU.theme == PROP_SUIT ? (u32)(S.motion + 2) * 100000u + (u32)fmaxf(S.frame, 0.0F) : 0;
    if (d && suitdraw_ready(d)) suit_shirt_draw(d, v, tick);
    else mesh_draw(S.gpu, s_parts, s_nparts, s_pal, s_npal, v);
}

// The boxes over the bind pose (the front's at the body's front, the back's at its back); the one facing the view edits.
void prop_box_overlay(ImDrawList *dl, ImVec2 p0, ImVec2 size, const Cam &c, bool hov)
{
    if (PU.theme != PROP_SHIRT || PU.pose != PP_T || !PU.bind_ok) return;
    DecalBox &b = PU.sh.box;
    const int edit = PU.snap == SNAP_FRONT ? 0 : PU.snap == SNAP_BACK ? 1 : -1;
    const f32 zf[2] = { PU.bmax.z, PU.bmin.z };
    const char sd = decalbox_side(&b);
    for (int k = 0; k < 2; k++) {
        if (!b.has[k] && k != edit) continue;
        const f32 *q = b.box[k];
        V3 cw[4] = { v3(PU.anchor[0] + q[0], PU.anchor[1] + q[3], zf[k]), v3(PU.anchor[0] + q[2], PU.anchor[1] + q[3], zf[k]), v3(PU.anchor[0] + q[2], PU.anchor[1] + q[1], zf[k]),
                     v3(PU.anchor[0] + q[0], PU.anchor[1] + q[1], zf[k]) };
        ImVec2 s[4];
        bool ok = b.has[k];
        for (int i = 0; i < 4 && ok; i++) ok = prop_proj(c, p0, size, cw[i], &s[i]);
        const bool used = sd == '2' || sd == (k ? 'b' : 'f');
        const ImU32 col = k == edit ? IM_COL32(255, 220, 60, 255) : used ? IM_COL32(120, 200, 255, 200) : IM_COL32(150, 150, 150, 160);
        if (ok) {
            for (int i = 0; i < 4; i++) dl->AddLine(s[i], s[(i + 1) % 4], col, k == edit ? 2.5F : 1.5F);
            dl->AddText(ImVec2(s[0].x + 3, s[0].y + 2), col, k ? (used ? "back (used)" : "back") : (used ? "front (used)" : "front"));
            if (k == edit)
                for (int i = 0; i < 4; i++) dl->AddRectFilled(ImVec2(s[i].x - 5, s[i].y - 5), ImVec2(s[i].x + 5, s[i].y + 5), col);
        }
        if (k != edit) continue;
        // the drag: corners (0 top left, 1 top right, 2 bottom right, 3 bottom left), edges (4 top, 5 right, 6 bottom, 7 left), inside (8),
        // elsewhere a new box (9)
        const ImVec2 m = ImGui::GetIO().MousePos;
        if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().KeyAlt) {
            PU.bdrag = 9;
            if (ok) {
                for (int i = 0; i < 4; i++)
                    if (fabsf(m.x - s[i].x) < 9 && fabsf(m.y - s[i].y) < 9) PU.bdrag = i;
                const f32 xl = fminf(s[0].x, s[1].x), xr = fmaxf(s[0].x, s[1].x), yt = fminf(s[0].y, s[3].y), yb = fmaxf(s[0].y, s[3].y);
                if (PU.bdrag == 9 && m.x > xl - 6 && m.x < xr + 6 && m.y > yt - 6 && m.y < yb + 6) {
                    PU.bdrag = fabsf(m.y - yt) < 6 ? 4 : fabsf(m.y - yb) < 6 ? 6 : fabsf(m.x - xl) < 6 ? (k ? 5 : 7) : fabsf(m.x - xr) < 6 ? (k ? 7 : 5) : 8;
                }
            }
            PU.bdrag_side = k;
            memcpy(PU.bdrag_box, b.box[k], sizeof PU.bdrag_box);
            if (!prop_ray_z(c, p0, size, m, zf[k], &PU.bdrag_p0)) PU.bdrag = -1;
        }
        if (PU.bdrag >= 0 && PU.bdrag_side == k && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            V3 p;
            if (prop_ray_z(c, p0, size, m, zf[k], &p)) {
                const f32 dx = p.x - PU.bdrag_p0.x, dy = p.y - PU.bdrag_p0.y;
                f32 x0 = PU.bdrag_box[0], y0 = PU.bdrag_box[1], x1 = PU.bdrag_box[2], y1 = PU.bdrag_box[3];
                const s32 g = PU.bdrag;
                if (g == 9) x0 = PU.bdrag_p0.x - PU.anchor[0], y0 = PU.bdrag_p0.y - PU.anchor[1], x1 = p.x - PU.anchor[0], y1 = p.y - PU.anchor[1];
                else if (g == 8) x0 += dx, x1 += dx, y0 += dy, y1 += dy;
                else {
                    // (in model terms: the box's x0 is the model's -x side, its y1 the top)
                    const bool top = g == 0 || g == 1 || g == 4, bottom = g == 2 || g == 3 || g == 6;
                    const bool sl = g == 0 || g == 3 || g == 7, sr = g == 1 || g == 2 || g == 5;   // (the screen's left / right)
                    const bool left_is_x0 = k == 0;   // (the back view's screen left is the model's +x)
                    if (top) y1 += dy;
                    if (bottom) y0 += dy;
                    if ((sl && left_is_x0) || (sr && !left_is_x0)) x0 += dx;
                    if ((sr && left_is_x0) || (sl && !left_is_x0)) x1 += dx;
                }
                if (x1 < x0) std::swap(x0, x1);
                if (y1 < y0) std::swap(y0, y1);
                const f32 v[4] = { x0, y0, x1, y1 };
                if (x1 - x0 > 1e-4F && y1 - y0 > 1e-4F) prop_box_set(k, v);
            }
        }
        if (PU.bdrag >= 0 && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            PU.bdrag = -1;
            prop_shirt_changed(true), prop_undo_push();
        }
    }
}

// The glasses' gizmo: the anchor's axes, a ring to drag (in the view's plane; shift: along the face's forward), the slot's origin.
bool prop_gizmo(ImDrawList *dl, ImVec2 p0, ImVec2 size, const Cam &c, bool hov)
{
    if (PU.theme != PROP_GLASSES || !EU.cur_set || PU.ab) return false;
    Mat43 G;
    if (!eye_world_matrix(EU.cur, &G)) return false;
    const V3 o = v3(G.m[3][0], G.m[3][1], G.m[3][2]);
    ImVec2 a0;
    if (!prop_proj(c, p0, size, o, &a0)) return false;
    const ImU32 col[3] = { IM_COL32(255, 80, 80, 255), IM_COL32(80, 255, 80, 255), IM_COL32(90, 140, 255, 255) };
    for (int k = 0; k < 3; k++) {
        ImVec2 a1;
        if (prop_proj(c, p0, size, add(o, mul(v3(G.m[k][0], G.m[k][1], G.m[k][2]), 0.7F)), &a1)) dl->AddLine(a0, a1, col[k], 2.0F);
    }
    const ImVec2 m = ImGui::GetIO().MousePos;
    const bool near = fabsf(m.x - a0.x) < 14 && fabsf(m.y - a0.y) < 14;
    dl->AddCircle(a0, 11.0F, near || PU.gizmo ? IM_COL32(255, 240, 120, 255) : IM_COL32(255, 210, 60, 220), 20, 2.5F);
    if (hov && near && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) PU.gizmo = true;
    if (PU.gizmo && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const ImVec2 d = ImGui::GetIO().MouseDelta;
        const f32 depth = dot(sub(o, c.eye), c.fwd);
        const f32 k = 2.0F * depth * tanf(S.fov * 0.5F * 3.14159265F / 180.0F) / size.y;   // world units a pixel at the glasses
        V3 dw;
        if (ImGui::GetIO().KeyShift) dw = mul(norm(v3(G.m[2][0], G.m[2][1], G.m[2][2])), -d.y * k);
        else dw = add(mul(c.right, d.x * k), mul(c.up, -d.y * k));
        if (d.x != 0 || d.y != 0) prop_glasses_move(dw);
    }
    if (PU.gizmo && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) PU.gizmo = false, prop_undo_push();
    // Blender-style: G moves the glasses with the mouse, S scales them (the mouse's distance from them), R turns them (about the axis nearest the view, or X / Y / Z: the anchor's
    // right / up / forward, its pitch / yaw / roll); left click or Enter keeps it, right click or Esc puts it back.
    ImGuiIO &io = ImGui::GetIO();
    if (!PU.modal && hov && !PU.gizmo && !io.WantTextInput && !io.KeyCtrl && !io.KeySuper) {
        const int start = ImGui::IsKeyPressed(ImGuiKey_G, false) ? 1 : ImGui::IsKeyPressed(ImGuiKey_R, false) ? 2 : ImGui::IsKeyPressed(ImGuiKey_S, false) ? 3 : 0;
        if (start) {
            PU.modal = start, PU.modal_axis = -1, PU.modal_from = EU.cur, PU.modal_ang = atan2f(m.y - a0.y, m.x - a0.x);
            PU.modal_d0 = fmaxf(8.0F, sqrtf((m.x - a0.x) * (m.x - a0.x) + (m.y - a0.y) * (m.y - a0.y)));
        }
    }
    if (PU.modal) {
        for (int k = 0; k < 3; k++)
            if (ImGui::IsKeyPressed(k == 0 ? ImGuiKey_X : k == 1 ? ImGuiKey_Y : ImGuiKey_Z, false)) PU.modal_axis = PU.modal_axis == k ? -1 : k;
        if (PU.modal_axis >= 0) {   // the axis drawn long through the glasses
            const V3 ax = norm(v3(G.m[PU.modal_axis][0], G.m[PU.modal_axis][1], G.m[PU.modal_axis][2]));
            ImVec2 e0, e1;
            if (prop_proj(c, p0, size, add(o, mul(ax, -3.0F)), &e0) && prop_proj(c, p0, size, add(o, mul(ax, 3.0F)), &e1)) dl->AddLine(e0, e1, col[PU.modal_axis], 1.5F);
        }
        if (PU.modal == 1) {
            const ImVec2 d = io.MouseDelta;
            if (d.x != 0 || d.y != 0) {
                const f32 depth = dot(sub(o, c.eye), c.fwd);
                const f32 k = 2.0F * depth * tanf(S.fov * 0.5F * 3.14159265F / 180.0F) / size.y;
                V3 dw = add(mul(c.right, d.x * k), mul(c.up, -d.y * k));
                if (PU.modal_axis >= 0) {   // the mouse's move along the axis as drawn on screen
                    const V3 ax = norm(v3(G.m[PU.modal_axis][0], G.m[PU.modal_axis][1], G.m[PU.modal_axis][2]));
                    const f32 sx = dot(ax, c.right), sy = -dot(ax, c.up), sl = sqrtf(sx * sx + sy * sy);
                    const f32 px = sl > 1e-3F ? (d.x * sx + d.y * sy) / sl : -d.y;   // (the axis pointing at the camera: up / down moves it)
                    dw = mul(ax, px * k / (sl > 1e-3F ? sl : 1.0F));
                }
                prop_glasses_move(dw);
            }
        } else if (PU.modal == 3) {   // (one scale for the whole frame: X / Y / Z don't apply)
            const f32 dd = sqrtf((m.x - a0.x) * (m.x - a0.x) + (m.y - a0.y) * (m.y - a0.y));
            const f32 sc = PU.modal_from.scale * fmaxf(0.05F, dd / PU.modal_d0);
            if (sc != EU.cur.scale) EU.cur.scale = sc, prop_glasses_edit();
            dl->AddLine(a0, m, IM_COL32(255, 255, 255, 120), 1.0F);
        } else {
            const f32 ang = atan2f(m.y - a0.y, m.x - a0.x);
            f32 da = ang - PU.modal_ang;
            da = da > 3.14159265F ? da - 6.2831853F : da < -3.14159265F ? da + 6.2831853F : da;
            PU.modal_ang = ang;
            int ax = PU.modal_axis;
            f32 sign = 1.0F;
            if (ax < 0) {   // the anchor's axis nearest the view's
                f32 best = -1.0F;
                for (int k = 0; k < 3; k++) {
                    const f32 dd = dot(norm(v3(G.m[k][0], G.m[k][1], G.m[k][2])), c.fwd);
                    if (fabsf(dd) > best) best = fabsf(dd), ax = k, sign = dd < 0 ? 1.0F : -1.0F;
                }
            } else {
                sign = dot(norm(v3(G.m[ax][0], G.m[ax][1], G.m[ax][2])), c.fwd) < 0 ? 1.0F : -1.0F;
            }
            if (da != 0.0F) EU.cur.rot[ax] += sign * da * 57.2957795F, prop_glasses_edit();
            dl->AddLine(a0, m, IM_COL32(255, 255, 255, 120), 1.0F);
        }
        const bool keep = ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
        const bool undo = ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (keep) PU.modal = 0, prop_undo_push();
        else if (undo) PU.modal = 0, EU.cur = PU.modal_from, prop_glasses_edit();
        if (PU.modal) {
            static const char *kAx[3] = { "X (right)", "Y (up)", "Z (forward)" };
            dl->AddText(ImVec2(p0.x + 8, p0.y + size.y - 22), IM_COL32(255, 240, 160, 255), PU.modal == 3 ? "SCALE  (click / Enter: keep, right click / Esc: cancel)" : PU.modal == 1 ? (PU.modal_axis < 0 ? "MOVE  (X / Y / Z: an axis, click / Enter: keep, right click / Esc: cancel)" : kAx[PU.modal_axis]) : (PU.modal_axis < 0 ? "ROTATE about the view  (X / Y / Z: an axis, click / Enter: keep, right click / Esc: cancel)" : kAx[PU.modal_axis]));
        }
        return true;
    }
    return near || PU.gizmo;
}

void prop_view_panel(f32 w, f32 h)
{
    ImGui::BeginChild("propview", ImVec2(w, h), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImVec2 avail = ImGui::GetContentRegionAvail();
    avail.y -= ImGui::GetFrameHeightWithSpacing() * 2.0F + 4.0F;
    const f32 sc = ImGui::GetIO().DisplayFramebufferScale.x;
    const u32 pw = (u32)(avail.x * sc), ph = (u32)(avail.y * sc);
    if (pw < 16 || ph < 16 || !S.have) {
        ImGui::EndChild();
        return;
    }
    if (!S.vt || S.vw != pw || S.vh != ph) {
        mesh_target_destroy(S.vt);
        S.vt = mesh_target_create(pw, ph);
        S.vw = pw, S.vh = ph;
    }
    prop_apply_pose();
    if (PU.need_frame) {   // (framed on the view as it is: the pose drawn, the view's own shape)
        PU.need_frame = false;
        frame_camera();
        if (PU.theme == PROP_GLASSES && EU.cur_set && pose_now()) {   // (the face's three-quarter view)
            V3 p, f;
            f32 w;
            if (eye_world_frame(EU.cur, &p, &f, &w)) S.yaw = atan2f(f.x, f.z) + 0.5F;
        }
    }
    prop_apply_snap();
    mesh_target_begin(S.vt, 0.13F, 0.14F, 0.17F);
    if (pose_now()) {
        Cam c = camera(pw, ph);
        MeshView v;
        memset(&v, 0, sizeof v);
        memcpy(v.view_proj, c.vp, sizeof v.view_proj);
        memcpy(v.view, c.view, sizeof v.view);
        S.be->light(&v);
        prop_draw(&v);
    }
    mesh_target_end(S.vt);
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddImage(tex_id(mesh_target_native(S.vt)), p0, ImVec2(p0.x + avail.x, p0.y + avail.y), ImVec2(0, 1), ImVec2(1, 0));
    ImGui::InvisibleButton("vp", avail, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    const bool hov = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    ImGuiIO &io = ImGui::GetIO();
    Cam c = camera(pw, ph);
    const bool giz = prop_gizmo(dl, p0, avail, c, hov);
    const bool boxes = PU.theme == PROP_SHIRT && PU.pose == PP_T && (PU.snap == SNAP_FRONT || PU.snap == SNAP_BACK) && !PU.ab;
    if (boxes) prop_box_overlay(dl, p0, avail, c, hov);
    else if (PU.theme == PROP_SHIRT && PU.pose == PP_T) prop_box_overlay(dl, p0, avail, c, false);
    const bool handles = prop_suit_overlay(dl, p0, avail, c, hov);
    // the camera: left-drag orbits (alt-drag in the box views), right / middle pans, the wheel zooms
    const bool orbit_ok = !giz && !PU.gizmo && !PU.modal && (!boxes || io.KeyAlt) && PU.bdrag < 0 && !handles && PU.cdrag < 0 && PU.xdrag < 0;
    if (active && orbit_ok && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0F)) {
        S.yaw -= io.MouseDelta.x * 0.01F, S.pitch += io.MouseDelta.y * 0.01F;
        S.pitch = S.pitch < -1.5F ? -1.5F : S.pitch > 1.5F ? 1.5F : S.pitch;
        PU.snap = SNAP_FREE;
    }
    if (active && (ImGui::IsMouseDragging(ImGuiMouseButton_Right) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle))) {
        const f32 k = S.dist * 2.0F * tanf(S.fov * 0.5F * 3.14159265F / 180.0F) / avail.y;
        S.target = add(S.target, add(mul(c.right, -io.MouseDelta.x * k), mul(c.up, io.MouseDelta.y * k)));
    }
    if (hov && io.MouseWheel != 0.0F) S.dist *= powf(0.88F, io.MouseWheel);
    ImGui::SetCursorScreenPos(ImVec2(p0.x + 6, p0.y + 4));
    if (PU.ab) ImGui::TextColored(ImVec4(1, 0.6F, 0.3F, 1), "SAVED (B)");
    else ImGui::TextColored(ImVec4(0.6F, 0.9F, 0.6F, 1), prop_dirty() ? "EDITED (B: the saved)" : "saved");
    ImGui::SetCursorScreenPos(ImVec2(p0.x + 6, p0.y + 24));
    ImGui::TextDisabled("%s", boxes ? "drag: a box (alt-drag orbits)   right-drag: pan   wheel: zoom" : PU.theme == PROP_GLASSES ? "G: move  R: rotate  S: scale (X/Y/Z: an axis)   drag the ring: move (shift: in / out)   drag: orbit   right-drag: pan   wheel: zoom"
                              : PU.theme == PROP_SUIT ? (PU.pose == PP_WAIT && S.frame <= 0.5F ? "drag a frame's dot: move it (shift: scale)   a cut's square: up / down   drag: orbit   right-drag: pan"
                                                                                                 : "the details' frames show at the wait pose's frame 0   a cut's square: up / down   drag: orbit")
                                                      : "drag: orbit   right-drag: pan   wheel: zoom   F: frame");
    ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + avail.y + 4));
    // the pose row
    const char *kPose[5] = { "T (bind)", "wait", "run", "smash", "win" };
    for (int i = 0; i < 5; i++) {
        if (i) ImGui::SameLine();
        if (ImGui::RadioButton(kPose[i], PU.pose == i)) PU.pose = i;
    }
    ImGui::SameLine();
    char nm[64];
    ImGui::SetNextItemWidth(170);
    if (ImGui::BeginCombo("##pm", PU.pose == PP_OTHER && S.motion >= 0 && S.motion != STUDIO_MOTION_REST ? S.be->motion_name(&S.m, S.motion, nm, sizeof nm) : "another motion",
                          ImGuiComboFlags_HeightLarge)) {
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##ms", "filter", S.motion_search, sizeof S.motion_search);
        for (s32 i = 0; i < S.m.nmotions; i++) {
            S.be->motion_name(&S.m, i, nm, sizeof nm);
            if (!icontains(nm, S.motion_search)) continue;
            if (ImGui::Selectable(nm, PU.pose == PP_OTHER && i == S.motion)) PU.pose = PP_OTHER, PU.pose_motion = i;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button(S.playing ? "pause" : "play")) S.playing = !S.playing;
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    ImGui::SliderFloat("##frame", &S.frame, 0.0F, S.mlen > 0 ? S.mlen : 1.0F, "frame %.0f");
    const char *kSnap[4] = { "free", "front (1)", "side (2)", "back (3)" };
    for (int i = 0; i < 4; i++) {
        if (i) ImGui::SameLine();
        if (ImGui::RadioButton(kSnap[i], PU.snap == i)) PU.snap = i;
    }
    ImGui::SameLine();
    if (ImGui::Button("frame (F)")) frame_camera();
    ImGui::SameLine();
    if (PU.theme == PROP_GLASSES && ImGui::Button("head close-up") && EU.cur_set) eye_aim_head(EU.cur, PU.snap == SNAP_SIDE ? 1.5707963F : 0.0F);
    if (PU.theme == PROP_SHIRT) ImGui::Checkbox("wide (as the theme's match)", &PU.wide_view);
    ImGui::EndChild();
}

// --- thumbnails ------------------------------------------------------------------------------------------------------------

// The costume's thumbnail, once its build is in (the wait pose, the glasses' head or the shirt's body, front), into the cache.
void prop_thumb_make()
{
    if (!prop_cache_dir()[0] || !PU.sd || PU.ab) return;
    const std::string key = prop_thumb_key(S.be->game, S.m.fighter, S.m.costume.label);
    if (PU.thumbs.count(key) && PU.thumbs[key] && PU.thumb_wait == 0) return;   // (made before: on the disk)
    if (++PU.thumb_wait < 3) return;
    if (PU.thumb_wait > 4) return;
    const bool warm = PU.thumb_wait == 3;   // (a first draw into the float target builds its pipelines: the next is read)
    if (!PU.tt) PU.tt = mesh_target_create_float(kThumb * 2, kThumb * 2);
    if (!PU.tt) return;
    const f32 sy = S.yaw, sp = S.pitch, sd = S.dist;
    const V3 st = S.target;
    const s32 km = S.motion;
    const f32 kf = S.frame;
    suitdraw_set_wide(PU.theme == PROP_SHIRT && PU.wide_view ? PU.wide : 0);
    if (!eye_pose(S.m.wait_motion, 0)) {
        S.motion = km, S.frame = kf;
        PU.thumbs[key] = NULL;
        return;
    }
    if (PU.theme == PROP_GLASSES) {
        V3 p, f;
        f32 w;
        if (!EU.cur_set || !eye_world_frame(EU.cur, &p, &f, &w)) {
            S.motion = km, S.frame = kf;
            PU.thumbs[key] = NULL;
            return;
        }
        S.target = p, S.dist = w * 4.0F / (2.0F * tanf(S.fov * 0.5F * 3.14159265F / 180.0F)), S.yaw = atan2f(f.x, f.z) + 0.35F, S.pitch = 0.05F;
    } else {
        V3 mn = v3(1e30F, 1e30F, 1e30F), mx = v3(-1e30F, -1e30F, -1e30F);
        const RmModel *rm = S.m.rm;
        for (u32 pi = 0; pi < s_nparts; pi++) {
            const RmPart *pt = &rm->p[s_parts[pi]];
            for (u32 di = 0; di < pt->ndraws; di++) {
                const RmDraw *d = &rm->d[pt->first_draw + di];
                for (u32 i = 0; i < d->count; i++) {
                    const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                    mn = v3(fminf(mn.x, q[0]), fminf(mn.y, q[1]), fminf(mn.z, q[2])), mx = v3(fmaxf(mx.x, q[0]), fmaxf(mx.y, q[1]), fmaxf(mx.z, q[2]));
                }
            }
        }
        S.target = mul(add(mn, mx), 0.5F);
        S.dist = fmaxf(mx.y - mn.y, mx.x - mn.x) * 0.55F / tanf(S.fov * 0.5F * 3.14159265F / 180.0F) + (mx.z - mn.z) * 0.5F, S.yaw = 0.0F, S.pitch = 0.05F;
    }
    const u32 N = kThumb * 2;
    mesh_target_begin(PU.tt, 0.12F, 0.13F, 0.16F);
    Cam c = camera(N, N);
    MeshView v;
    memset(&v, 0, sizeof v);
    memcpy(v.view_proj, c.vp, sizeof v.view_proj);
    memcpy(v.view, c.view, sizeof v.view);
    S.be->light(&v);
    prop_draw(&v);
    mesh_target_end(PU.tt);
    if (warm) mesh_programs_pump(3000.0);
    std::vector<f32> px((size_t)N * N * 4);
    std::vector<u8> img((size_t)kThumb * kThumb * 4);
    if (!warm && mesh_target_read(PU.tt, px.data())) {
        for (u32 y = 0; y < kThumb; y++)
            for (u32 x = 0; x < kThumb; x++) {
                f32 acc[3] = { 0, 0, 0 };
                for (u32 sy2 = 0; sy2 < 2; sy2++)
                    for (u32 sx = 0; sx < 2; sx++) {
                        const f32 *q = &px[((size_t)(N - 1 - (y * 2 + sy2)) * N + x * 2 + sx) * 4];
                        for (int k = 0; k < 3; k++) acc[k] += fminf(fmaxf(q[k], 0.0F), 1.0F);
                    }
                u8 *o = &img[((size_t)y * kThumb + x) * 4];
                for (int k = 0; k < 3; k++) o[k] = (u8)(acc[k] * 0.25F * 255.0F + 0.5F);
                o[3] = 255;
            }
        char p[900];
        snprintf(p, sizeof p, "%s/thumbs/%s.png", prop_cache_dir(), key.c_str());
        prop_mkdirs(p);
        write_png(p, img.data(), kThumb, kThumb);
        RmImage im = { (u16)kThumb, (u16)kThumb, img.data() };
        if (PU.thumbs.count(key)) mesh_image_destroy(PU.thumbs[key]);
        PU.thumbs[key] = mesh_image_upload(&im, true, false);
        PU.thumb_none.erase(key);
    }
    S.yaw = sy, S.pitch = sp, S.dist = sd, S.target = st;
    S.motion = km, S.frame = kf, S.sk_motion = -2;
}

// --- keys, the script ------------------------------------------------------------------------------------------------------

void prop_ab_press()
{
    PU.ab_down = 1, PU.ab_t = SDL_GetTicks() / 1000.0;
    PU.ab = !PU.ab;
}

void prop_keys()
{
    ImGuiIO &io = ImGui::GetIO();
    const bool ctrl = io.KeyCtrl || io.KeySuper;
    if (PU.ab_down && !ImGui::IsKeyDown(ImGuiKey_B)) {   // (held past a moment: back on release; a tap toggles)
        if (SDL_GetTicks() / 1000.0 - PU.ab_t > 0.3) PU.ab = false;
        PU.ab_down = 0;
    }
    if (io.WantTextInput) return;
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) prop_undo_go(io.KeyShift ? prop_ucur() + 1 : prop_ucur() - 1);
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) prop_undo_go(prop_ucur() + 1);
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) prop_save();
    if (ctrl) return;
    if (ImGui::IsKeyPressed(ImGuiKey_B, false)) prop_ab_press();
    if (ImGui::IsKeyPressed(ImGuiKey_J, false)) prop_step(1, io.KeyShift, false);
    if (ImGui::IsKeyPressed(ImGuiKey_K, false)) prop_step(-1, io.KeyShift, false);
    if (ImGui::IsKeyPressed(ImGuiKey_N, false)) prop_step(io.KeyShift ? -1 : 1, false, true);
    if (!PU.modal && ImGui::IsKeyPressed(ImGuiKey_X, false) && S.have) {
        const std::string k = prop_flag_key(S.be->game, S.m.fighter, S.m.costume.label);
        if (PU.flags.count(k)) PU.flags.erase(k);
        else PU.flags.insert(k);
        prop_flags_save();
    }
    if (ImGui::IsKeyPressed(ImGuiKey_1, false)) PU.snap = SNAP_FRONT;
    if (ImGui::IsKeyPressed(ImGuiKey_2, false)) PU.snap = SNAP_SIDE;
    if (ImGui::IsKeyPressed(ImGuiKey_3, false)) PU.snap = SNAP_BACK;
    if (ImGui::IsKeyPressed(ImGuiKey_T, false)) PU.pose = PP_T;
    if (ImGui::IsKeyPressed(ImGuiKey_W, false)) PU.pose = PP_WAIT;
    if (PU.theme == PROP_GLASSES && EU.cur_set) {   // (the nudge: a hundredth of the eye span, shift ten times that)
        const f32 st = io.KeyShift ? 0.05F : 0.01F;
        f32 d[3] = { 0, 0, 0 };
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) d[0] -= st;
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) d[0] += st;
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) d[1] += st;
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) d[1] -= st;
        if (ImGui::IsKeyPressed(ImGuiKey_PageUp)) d[2] += st;
        if (ImGui::IsKeyPressed(ImGuiKey_PageDown)) d[2] -= st;
        if (d[0] != 0 || d[1] != 0 || d[2] != 0) {
            for (int k = 0; k < 3; k++) EU.cur.off[k] += d[k];
            prop_glasses_edit(), prop_undo_push();
        }
    }
}

// $SM_PROP_EDIT (headless captures and the test): "key=value;..." applied once the costume is set up, in order:
//   glasses: off=x,y,z  rot=p,y,r  scale=s  reslot=N|auto  bind  tall  from0  reset  style=shades|round (the style drawn)
//   shirt:   front=x0,y0,x1,y1  back=...  side=front|back|both  skip=0|1  cut=NAME  keep=NAME  face=x,y,w,h  noface
//   suit:    region=JOINT:shirt|pants|none|above  hide=NAME  unhide=NAME  bare=NAME  unbare=NAME  body=humanoid|band|none  skirt=0|1
//            keep_cloth=0|1  cut_above=F  cut_below=F  offset=F  smooth=N  shirt_front=x,y,s (any detail slot)  own=0|1  from0  toall  reset
//            colorize=0|1  set=NAME  setcolor=#rrggbb  setslot=SLOT:FILE (FILE empty: none)  tune=KEY:VALUE (a [tuning] knob)
//   every prop: save  flag  ab (the saved shown)
// $SM_PROP_VIEW front|side|back, $SM_PROP_POSE T|wait|run|smash|win: the view; $SM_PROP_YAW / $SM_PROP_HEAD (prop_apply_snap).
// $SM_PROP_VIEW front|side|back|yaw:DEG[,PITCH[,head]] (a fixed turn in the model's frame: 0 its +z, 90 its +x; head: on the glasses), $SM_PROP_POSE T|wait|run|smash|win:
// the view.
void prop_script()
{
    if (PU.script_done) return;
    PU.script_done = true;
    if (const char *v = getenv("SM_PROP_VIEW")) {
        PU.snap = !strcmp(v, "front") ? SNAP_FRONT : !strcmp(v, "side") ? SNAP_SIDE : !strcmp(v, "back") ? SNAP_BACK : SNAP_FREE;
        PU.snap_pitch = 0.0F;
        if (sscanf(v, "yaw:%f,%f", &PU.snap_yaw, &PU.snap_pitch) >= 1) PU.snap = SNAP_YAW;   // (a fixed turn of the model's frame: the match's views)
        PU.snap_head = PU.snap == SNAP_YAW && strstr(v, ",head");
    }
    if (const char *p = getenv("SM_PROP_POSE"))
        PU.pose = !strcmp(p, "T") ? PP_T : !strcmp(p, "run") ? PP_RUN : !strcmp(p, "smash") ? PP_SMASH : !strcmp(p, "win") ? PP_WIN : PP_WAIT;
    const char *ed = getenv("SM_PROP_EDIT");
    if (!ed || !ed[0]) return;
    std::string all(ed);
    size_t at = 0;
    bool shirt_box = false, shirt_face = false;
    while (at <= all.size()) {
        size_t e = all.find(';', at);
        if (e == std::string::npos) e = all.size();
        std::string cmd = all.substr(at, e - at);
        at = e + 1;
        if (cmd.empty()) continue;
        const size_t eq = cmd.find('=');
        const std::string k = cmd.substr(0, eq), v = eq == std::string::npos ? "" : cmd.substr(eq + 1);
        f32 n[4] = { 0, 0, 0, 0 };
        const int nn = sscanf(v.c_str(), "%f,%f,%f,%f", &n[0], &n[1], &n[2], &n[3]);
        if (PU.theme == PROP_GLASSES && EU.cur_set) {
            if (k == "off" && nn == 3) memcpy(EU.cur.off, n, sizeof EU.cur.off), prop_glasses_edit();
            else if (k == "rot" && nn == 3) memcpy(EU.cur.rot, n, sizeof EU.cur.rot), prop_glasses_edit();
            else if (k == "scale" && nn == 1) EU.cur.scale = n[0], prop_glasses_edit();
            else if (k == "reslot") prop_glasses_reslot(v == "auto" ? -1 : atoi(v.c_str()));
            else if (k == "bind") prop_glasses_bind();
            else if (k == "from0") prop_glasses_from_c0();
            else if (k == "toall") prop_glasses_to_all();
            else if (k == "reset") prop_glasses_reset_auto();
            else if (k == "style") prop_glasses_style(eye_glasses_style_parse(v.c_str()));
        }
        if (PU.theme == PROP_SUIT) prop_suit_script(k, v);
        if (PU.theme == PROP_SHIRT) {
            DecalBox &b = PU.sh.box;
            if ((k == "front" || k == "back") && nn == 4) prop_box_set(k == "back", n), shirt_box = true;
            else if (k == "side") b.side = v == "both" ? '2' : v == "back" ? 'b' : 'f', shirt_box = true;
            else if (k == "skip") b.skip = atoi(v.c_str()) != 0, shirt_box = true;
            else if (k == "cut" && b.ncut < DECALBOX_JOINTS) snprintf(b.cut[b.ncut++], 32, "%s", v.c_str()), shirt_box = true;
            else if (k == "keep" && b.nkeep < DECALBOX_JOINTS) snprintf(b.keep[b.nkeep++], 32, "%s", v.c_str()), shirt_box = true;
            else if (k == "face" && nn == 4) memcpy(PU.sh.face, n, sizeof PU.sh.face), shirt_face = true;
            else if (k == "noface") PU.sh.face[0] = PU.sh.face[1] = 0.5F, PU.sh.face[2] = PU.sh.face[3] = 0.0F, shirt_face = true;
        }
        if (k == "save") {
            if (shirt_box || shirt_face) prop_shirt_changed(shirt_box), prop_build(false), shirt_box = shirt_face = false;
            if (PU.theme == PROP_SUIT && PU.want_build) prop_build(false);
            prop_save();
        } else if (k == "flag") {
            PU.flags.insert(prop_flag_key(S.be->game, S.m.fighter, S.m.costume.label)), prop_flags_save();
        } else if (k == "ab") {
            PU.script_ab = true;
        }
        prop_log("edit %s%s%s", k.c_str(), v.empty() ? "" : "=", v.c_str());
    }
    if (shirt_box || shirt_face) prop_shirt_changed(shirt_box), prop_build(false);
    if (PU.theme == PROP_SUIT && PU.want_build) prop_build(false);
    if (PU.script_ab) PU.ab = true;
    prop_undo_push();
}

// $SM_PROP_LIST=1: every costume of the game with its mark, logged (the test reads them).
void prop_list_log()
{
    static bool done;
    if (done || !getenv("SM_PROP_LIST")) return;
    done = true;
    for (s32 i = 0; i < S.nf; i++) {
        const PropFighter &pf = prop_fighter(S.names[i]);
        for (size_t c = 0; c < pf.cos.size(); c++) {
            char why[96];
            const s32 st = prop_status(S.names[i], (s32)c, pf.cos[c].label, why, sizeof why);
            const bool flag = PU.flags.count(prop_flag_key(S.be->game, S.names[i], pf.cos[c].label)) != 0;
            prop_log("list %s %s %s %s: %d %s%s", kPropTheme[PU.theme], S.be->game, S.names[i], pf.cos[c].label, (int)st, why, flag ? " flagged" : "");
        }
    }
}

// --- the tab ---------------------------------------------------------------------------------------------------------------

void prop_init(const StudioArgs *args)
{
    if (!PU.inited) {
        PU.inited = true;
        PU.props_theme = -1, PU.pose = PP_WAIT, PU.snap = SNAP_FREE, PU.wide_view = true, PU.bdrag = PU.fdrag = -1, PU.gucur = PU.sucur = PU.xucur = -1;
        PU.cdrag = PU.xdrag = -1;
        PU.gstyle = eye_glasses_style_parse(getenv("SM_PROP_GLASSES_STYLE")) == EYE_GLASSES_ROUND ? EYE_GLASSES_ROUND : EYE_GLASSES_SHADES;
    }
    const char *t = args && args->prop_theme ? args->prop_theme : getenv("SM_PROP_THEME");
    if (t) PU.theme = !strcmp(t, "shirt") || !strcmp(t, "weeb") ? PROP_SHIRT : !strcmp(t, "suit") ? PROP_SUIT : PROP_GLASSES;
    PU.setup = false;
}

bool prop_thumb_pending()
{
    return PU.setup && PU.sd && !PU.ab && prop_cache_dir()[0] && !PU.thumbs.count(prop_thumb_key(S.be->game, S.m.fighter, S.m.costume.label));
}

bool prop_busy() { return S.tab == TAB_PROP && S.have && (!PU.setup || !PU.script_done || PU.want_build || prop_thumb_pending()); }

void prop_tab(f32 H, f32 left, f32 mid, f32 right)
{
    if (S.have && !S.job) prop_setup();
    if (PU.setup && S.have) prop_script(), prop_list_log();
    if (PU.want_build && SDL_GetTicks() / 1000.0 >= PU.build_at && PU.bdrag < 0 && PU.cdrag < 0 && PU.xdrag < 0) prop_build(false);
    if (PU.theme == PROP_GLASSES && EU.cur_set && prop_dirty() != EU.dirty) EU.dirty = prop_dirty();
    prop_keys();
    ImGui::BeginChild("propleft", ImVec2(left, H));
    prop_list_panel(H);
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("propcenter", ImVec2(mid, H));
    prop_view_panel(mid, H);
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("propright", ImVec2(right, H));
    if (S.have) {
        bool flag = PU.flags.count(prop_flag_key(S.be->game, S.m.fighter, S.m.costume.label)) != 0;
        ImGui::Text("%s  %s", S.disp[S.cur >= 0 ? S.cur : 0], S.m.costume.label);
        ImGui::SameLine();
        if (ImGui::Checkbox("looks wrong (X)", &flag)) {
            const std::string k = prop_flag_key(S.be->game, S.m.fighter, S.m.costume.label);
            if (flag) PU.flags.insert(k);
            else PU.flags.erase(k);
            prop_flags_save();
        }
        const bool dirty = prop_dirty();
        if (ImGui::Button(dirty ? "save *  (ctrl+S)" : "save  (ctrl+S)")) prop_save();
        ImGui::SameLine();
        ImGui::BeginDisabled(prop_ucur() <= 0);
        if (ImGui::Button("undo")) prop_undo_go(prop_ucur() - 1);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(prop_ucur() + 1 >= prop_usize());
        if (ImGui::Button("redo")) prop_undo_go(prop_ucur() + 1);
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(PU.ab ? "A/B: saved" : "A/B: edited")) PU.ab = !PU.ab;
        ImGui::SameLine();
        if (ImGui::Button("revert")) {
            if (PU.theme == PROP_GLASSES) EU.cur = PU.ga_saved;
            else if (PU.theme == PROP_SUIT) PU.su = PU.su_saved, PU.xset = PU.xset_saved, PU.xtune = PU.xtune_saved, prop_suit_changed(true);
            else PU.sh = PU.sh_saved, prop_shirt_changed(true);
            prop_undo_push();
        }
        if (PU.msg[0]) ImGui::TextWrapped("%s", PU.msg);
        ImGui::TextDisabled("J / K next / previous (shift: fighter), N next flagged, B A/B");
        ImGui::Separator();
        ImGui::BeginChild("propknobs", ImVec2(0, 0));
        if (PU.theme == PROP_GLASSES) prop_glasses_panel();
        else if (PU.theme == PROP_SUIT) prop_suit_panel(right - 16.0F);
        else prop_shirt_panel(right - 16.0F);
        ImGui::EndChild();
    }
    ImGui::EndChild();
    if (S.have && PU.setup && !PU.want_build) prop_thumb_make();
}

void prop_shutdown()
{
    prop_release();
    suitdraw_edit_suit(NULL, NULL, 0, NULL, NULL, NULL, NULL, false);
    suittext_free(PU.st);
    PU.st = NULL;
    decalbox_free(PU.dbf);
    PU.dbf = NULL;
    mesh_image_destroy(PU.pic);
    PU.pic = NULL;
    for (auto &t : PU.thumbs) mesh_image_destroy(t.second);
    PU.thumbs.clear();
    mesh_target_destroy(PU.tt);
    PU.tt = NULL;
    suitdraw_set_wide(0);
}
