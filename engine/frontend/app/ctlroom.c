// ctlroom.c — see ctlroom.h.
#include "ctlroom.h"

#include <stdio.h>
#include <string.h>

#include "ctlscreen.h"
#include "ctltable.h"
#include "settings.h"
#include "shellw.h"

#define PORTS 4   // (SESSION_MAX_PLAYERS: the select screen's line names up to four local players)

static struct {
    CtlRoomSession ses;
    SmInputRule room_copy;             // the session's rules, copied (the pointer is only good for the frame)
    bool have_room;
    SmInputRule rule;                  // what the rules page asks for
    bool rule_init, rule_changed;
} R;

void ctlroom_set_session(const CtlRoomSession *rs)
{
    R.ses = *rs;
    R.have_room = rs->room != NULL;
    if (rs->room) R.room_copy = *rs->room;
    R.ses.room = R.have_room ? &R.room_copy : NULL;
}

static void rule_init(void)
{
    if (!R.rule_init) sm_inrule_init(&R.rule, SM_INRULE_NEW_ROOM), R.rule_init = true;
}

void ctlroom_set_rule(const SmInputRule *r)
{
    R.rule = *r;
    sm_inrule_sanitize(&R.rule);
    R.rule_init = true;
}

const SmInputRule *ctlroom_rule(void)
{
    rule_init();
    return &R.rule;
}

bool ctlroom_take_rule_changed(void)
{
    bool c = R.rule_changed;
    R.rule_changed = false;
    return c;
}

void ctlroom_open_rules(Shell *sh)
{
    rule_init();
    // in a session the page starts from the room's rules as they stand (a change made elsewhere, the command line's)
    if (R.have_room && memcmp(&R.rule, &R.room_copy, sizeof R.rule) && !R.rule_changed) R.rule = R.room_copy;
    shell_open(sh, SHELL_INRULE);
}

// --- the rules' words --------------------------------------------------------------------------------------------------------

// The tab whose table shows a sim option (All games first; SSB64's layout, Melee's UCF ... are on their game's tab only).
static s32 opt_tab(SmInOpt o)
{
    if (ctlt_row(CTLP_TAB_ALL, (CtlField)o)) return CTLP_TAB_ALL;
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if (ctlt_row(CTLP_TAB_GAME(g), (CtlField)o)) return CTLP_TAB_GAME(g);
    return CTLP_TAB_ALL;
}

static const char *opt_label(SmInOpt o)
{
    const CtltRow *row = ctlt_row(opt_tab(o), (CtlField)o);
    return row ? row->label : sm_inopt_name(o);
}

static const char *forced_text(SmInOpt o, s32 v, char *out, size_t n) { return ctlt_value_text(opt_tab(o), (CtlField)o, v, out, n); }

const char *ctlroom_rule_summary(const SmInputRule *r, char *out, size_t n)
{
    out[0] = 0;
    size_t k = 0;
    for (s32 i = 0; r && i < SM_INOPT_COUNT && k + 1 < n; i++) {
        if (!sm_inrule_own((SmInOpt)i) || !sm_inrule_sets(r, (SmInOpt)i)) continue;
        char v[64];
        if (r->mode[i] == SM_INRULE_DEFAULT) snprintf(v, sizeof v, "GAME DEFAULT");
        else forced_text((SmInOpt)i, r->value[i], v, sizeof v);
        int w = snprintf(out + k, n - k, "%s%s %s", k ? ", " : "", opt_label((SmInOpt)i), v);
        if (w < 0) break;
        k += (size_t)w < n - k ? (size_t)w : n - k - 1;
    }
    return out;
}

// A rule's position in the cycle: 0 players choose, 1 game default, 2.. forced to the option's offered values (not 0).
static s32 rule_cycle(SmInOpt o, s32 vals[CTLT_MAX_VALUES], s32 *nvals)
{
    *nvals = ctlt_values(opt_tab(o), (CtlField)o, vals);
    return 1 + (*nvals > 1 ? *nvals - 1 : 0);   // choose, default, then each value but the first (0: the default)
}

static s32 rule_index(const SmInputRule *r, SmInOpt o)
{
    s32 vals[CTLT_MAX_VALUES], nv;
    rule_cycle(o, vals, &nv);
    if (r->mode[o] == SM_INRULE_CHOOSE) return 0;
    if (r->mode[o] == SM_INRULE_DEFAULT) return 1;
    for (s32 i = 1; i < nv; i++)
        if (vals[i] == r->value[o]) return 1 + i;
    return 1;   // (a forced value the table doesn't offer: shown as the default's slot until changed)
}

static void rule_from_index(SmInputRule *r, SmInOpt o, s32 idx)
{
    s32 vals[CTLT_MAX_VALUES], nv;
    rule_cycle(o, vals, &nv);
    if (idx <= 0) sm_inrule_set(r, o, SM_INRULE_CHOOSE, 0);
    else if (idx == 1 || nv < 2) sm_inrule_set(r, o, SM_INRULE_DEFAULT, 0);
    else sm_inrule_set(r, o, SM_INRULE_FORCE, vals[idx - 1 < nv ? idx - 1 : nv - 1]);
}

static const char *rule_text(const SmInputRule *r, SmInOpt o, char *out, size_t n)
{
    if (r->mode[o] == SM_INRULE_CHOOSE) snprintf(out, n, "PLAYERS CHOOSE");
    else if (r->mode[o] == SM_INRULE_DEFAULT) snprintf(out, n, "EVERYONE: GAME DEFAULT");
    else {
        char v[64];
        snprintf(out, n, "FORCED: %s", forced_text(o, r->value[o], v, sizeof v));
    }
    return out;
}

// --- the rules page ----------------------------------------------------------------------------------------------------------

bool ctlroom_rules_page(Shell *sh, UiDrawList *dl, const f32 vis[4])
{
    (void)vis;
    rule_init();
    shw_title(dl, 8.0F, 6.0F, 8.0F, shw_col(SHW_TEXT), "ROOM INPUT RULES");
    if (shw_button(sh, dl, (UiRect){ 270.0F, 5.0F, 42.0F, 9.0F }, "BACK", true) || sh->back) return true;
    const bool can = R.ses.can_rule || !R.ses.running;
    const SmInputRule *shown = can ? &R.rule : R.have_room ? &R.room_copy : &R.rule;
    shw_text_fit(dl, 8.0F, 18.0F, 304.0F, 3.0F, shw_col(SHW_DIM),
                 !R.ses.running ? "FOR THE NEXT LOCAL SESSION OR ROOM YOU HOST: PER GAMEPLAY OPTION, WHO DECIDES"
                 : can ? "PER GAMEPLAY OPTION, WHO DECIDES: THE PLAYERS (THEIR PROFILES), THE GAME'S OWN DEFAULT, OR A FORCED VALUE"
                       : "THE HOST SETS THESE: SHOWN AS THE ROOM HAS THEM");
    const f32 rh = 9.6F, x = 8.0F, w = 200.0F;
    f32 y = 25.0F;
    for (s32 i = 0; i < SM_INOPT_COUNT; i++) {
        const SmInOpt o = (SmInOpt)i;
        if (!sm_inrule_own(o)) continue;   // (the buffer in a pack: the buffer's rule decides it)
        char val[96];
        rule_text(shown, o, val, sizeof val);
        UiRect row = { x, y, w, rh - 1.4F };
        if (can) {
            s32 d = shw_cycler(sh, dl, row, opt_label(o), val);
            if (d) {
                s32 vals[CTLT_MAX_VALUES], nv;
                const s32 nidx = rule_cycle(o, vals, &nv) + 1;
                s32 idx = ((rule_index(&R.rule, o) + d) % nidx + nidx) % nidx;
                rule_from_index(&R.rule, o, idx);
                R.rule_changed = true;
            }
        } else {
            shw_frame(dl, row, shw_col(SHW_PANEL), shw_col(SHW_FRAME));
            shw_text_fit(dl, row.x + 2.0F, row.y + (row.h - 3.2F) * 0.5F, row.w * 0.42F - 3.0F, 3.2F, shw_col(SHW_DIM), opt_label(o));
            shw_text_fit(dl, row.x + row.w * 0.42F, row.y + (row.h - 3.2F) * 0.5F, row.w * 0.58F - 2.0F, 3.2F,
                         sm_inrule_sets(shown, o) ? shw_col(SHW_ACCENT) : shw_col(SHW_TEXT), val);
        }
        {   // which games read it (the rows' tab): a hint to the right
            const s32 t = opt_tab(o);
            shw_text_fit(dl, x + w + 4.0F, y + 2.4F, 100.0F, 2.6F, shw_col(SHW_FAINT), t == CTLP_TAB_ALL ? "EVERY GAME THAT HAS IT" : ctlt_tab_title(t));
        }
        y += rh;
    }
    if (can) {
        y += 2.0F;
        if (shw_button(sh, dl, (UiRect){ x, y, 70.0F, 9.0F }, "ALL: PLAYERS CHOOSE", true)) sm_inrule_init(&R.rule, SM_INRULE_CHOOSE), R.rule_changed = true;
        if (shw_button(sh, dl, (UiRect){ x + 74.0F, y, 70.0F, 9.0F }, "ALL: GAME DEFAULT", true)) sm_inrule_init(&R.rule, SM_INRULE_DEFAULT), R.rule_changed = true;
        if (R.have_room && memcmp(&R.rule, &R.room_copy, sizeof R.rule))
            shw_text(dl, x + 150.0F, y + 3.0F, 2.8F, shw_col(SHW_DIM), R.ses.netplay ? "SENDING TO THE ROOM..." : "APPLIED WHEN THE GAME RESUMES");
    }
    shw_text_fit(dl, 8.0F, 172.0F, 304.0F, 2.5F, shw_col(SHW_FAINT),
                 "A RULE TAKES EFFECT AT THE NEXT LOCK-IN.  PLAYERS SEE \"SET BY ROOM\" ON THEIR CONTROLS SCREEN.  B: BACK");
    return false;
}

// --- the select screen's line ------------------------------------------------------------------------------------------------

void ctlroom_css_line(UiDrawList *dl, const f32 vis[4], u8 ports, s32 me, const char names[][CTLN_LEN])
{
    if (!ports) return;
    char line[256];
    size_t k = (size_t)snprintf(line, sizeof line, "CONTROLS");
    for (s32 p = 0; p < PORTS && k < sizeof line; p++) {
        if (!(ports >> p & 1u)) continue;
        const char *name = names[me >= 0 ? 0 : p];   // (a room: this machine's stream is its first)
        k += (size_t)snprintf(line + k, sizeof line - k, "  P%d: %s", (int)(me >= 0 ? me : p) + 1, name[0] ? name : "+ (DEFAULTS)");
    }
    if (k < sizeof line) snprintf(line + k, sizeof line - k, "   (MENU: YOUR CONTROLLER'S NAME)");
    // (right of the players' boxes: at most the screen's right 36%, the text shrunk to fit; Orbitron, the UI face, is wide)
    const f32 h = 2.6F, tw = shw_text_w(line, h), x1 = vis[2] - 3.0F, y = vis[3] - 9.0F, xmin = vis[2] - 0.36F * (vis[2] - vis[0]);
    const f32 x0 = x1 - tw > xmin ? x1 - tw : xmin;
    uidl_rect(dl, x0 - 1.5F, y - 1.0F, x1 - x0 + 3.0F, h + 2.0F, ui_rgba(10, 10, 18, 170));
    shw_text_fit(dl, x0, y, x1 - x0, h, ui_rgba(220, 220, 235, 255), line);
}
