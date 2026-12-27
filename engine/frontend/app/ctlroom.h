// ctlroom.h — the select screen's controls: the room's input rules and the select screen's line naming each local player's
// controller name (research/ui/controls_plan.md §2, §5; FRONTEND §3.10 "The controls screen", "Controller names").
//
// SHELL_INRULE, a shell page on the shell's widgets (shellw.h), reached from SETTINGS > NETWORK's ROOM INPUT RULES row (2026-12-20;
// before, a button on HOME over a session), in a session or before one (the rules then apply to the next local session or the room
// this machine hosts; kept in the settings, LocalSettings.room_rule): the room's input rules (sm_inopts.h
// SmInputRule), per sim option PLAYERS CHOOSE / EVERYONE: GAME DEFAULT / FORCED: a value. Only a local session's player or a room's
// host changes them (anyone else reads them). (The PLAYERS' PROFILES page, a profile per port, went with the ports on 2026-12-17:
// a player's layout is their controller's name's, chosen on HOME's devices strip.)
//
// The app turns the choices into what goes on the wire: each player's layout resolved per game, stamped as PAD_SYS_OPTS frames on
// their stream (a local session's own streams, netplay_set_input_opts in a room), and the rules as the host's PAD_SYS_INRULE frames
// (fsession_opts_frame / fsession_inrule_frame). Retained state here is fine (local surface: nothing here is synced; the frames are).
#pragma once
#include "ctlname.h"
#include "ctlprofile.h"
#include "shell.h"
#include "sm_inopts.h"

// What the app says about its session, each frame (before shell_frame).
typedef struct CtlRoomSession {
    bool running;              // a session (local) or a room (netplay, seated or watching)
    bool netplay;
    s32 me;                    // netplay: this machine's lane (-1: watching); a local session: unused
    u8 joined;                 // the ports joined on the select screen as humans (MenuState.active, not CPUs; bit per port)
    bool can_rule;             // may change the room's rules: a local session, the room's host, or no session yet
    const SmInputRule *room;   // the session's rules now (FsState.inrule); NULL: none (the page edits the next session's)
} CtlRoomSession;
void ctlroom_set_session(const CtlRoomSession *rs);

// The rules the page asks for (the app's starting value: the command line's --room-input-rule over SM_INRULE_NEW_ROOM) and
// whether the page changed them since the last call (the app stamps them: the host's frames, or the next session's).
void ctlroom_set_rule(const SmInputRule *r);
const SmInputRule *ctlroom_rule(void);
bool ctlroom_take_rule_changed(void);

void ctlroom_open_rules(Shell *sh);
// The page: draws and handles input; true when left (BACK, B, Esc: back to SETTINGS).
bool ctlroom_rules_page(Shell *sh, UiDrawList *dl, const f32 vis[4]);

// The select screen's line (bottom right, under the game's own screen, the shell closed): each joined local player's controller
// name (names[p]: local stream p's, "" none) and how to change it. `ports`: the ports to name (bit per port; a room: this
// machine's player only, stream 0, named as its lane `me`).
void ctlroom_css_line(UiDrawList *dl, const f32 vis[4], u8 ports, s32 me, const char names[][CTLN_LEN]);

// "SET BY ROOM: BUFFER 1 FRAME, UCF GAME DEFAULT" for the rules' set options ("" when none). Returns out.
const char *ctlroom_rule_summary(const SmInputRule *r, char *out, size_t n);
