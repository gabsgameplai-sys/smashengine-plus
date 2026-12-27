// shell_online.c — the shell's online pages (shell.h; research/ui/netplay_hosting_plan.md phase 2): PLAY LAN with its two
// entries (host a room, join a room), the host and join forms, the room screen, and the on-screen keyboard a pad types into
// the pages' text fields with.
//
// Rooms are peer to peer with no server: hosting runs the room inside this app (hostrelay.h) and joiners dial this machine's
// address, so the room screen lists every address it has, labelled by the network it is on (netaddr.h): the LAN, a VPN
// adapter, or a public one (which needs the UDP port forwarded).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shell_online.h"
#include "shellw.h"

#define TITLE_H 8.0F

static void ctext(UiDrawList *dl, f32 cx, f32 y, f32 h, u32 col, const char *s) { shw_text(dl, cx - shw_text_w(s, h) * 0.5F, y, h, col, s); }

static bool back_button(Shell *sh, UiDrawList *dl, const char *label)
{
    return shw_button(sh, dl, (UiRect){ 262.0F, 5.0F, 50.0F, 9.0F }, label, true) || sh->back;
}

// The last attempt's failure, in a red-bordered box (nothing when there is none). Returns the height used.
static f32 fail_box(Shell *sh, UiDrawList *dl, f32 x, f32 y, f32 w)
{
    if (!sh->fail[0]) return 0.0F;
    const f32 h = 21.0F;
    shw_frame(dl, (UiRect){ x, y, w, h }, shw_col(SHW_PANEL), shw_col(SHW_BAD));
    shw_text(dl, x + 3.0F, y + 2.0F, 3.0F, shw_col(SHW_BAD), "COULD NOT CONNECT");
    char up[320];
    size_t i = 0;
    for (; sh->fail[i] && i + 1 < sizeof up; i++) up[i] = (char)(sh->fail[i] >= 'a' && sh->fail[i] <= 'z' ? sh->fail[i] - 32 : sh->fail[i]);
    up[i] = 0;
    shw_wrapped(dl, x + 3.0F, y + 7.0F, w - 6.0F, 2.8F, shw_col(SHW_TEXT), up, 3);
    return h + 3.0F;
}

static void begin_connect(Shell *sh)
{
    sh->fail[0] = 0;
    sh->conn_from = sh->screen;
    shell_open(sh, SHELL_ROOM);
}

// --- PLAY LAN ------------------------------------------------------------------------------------------

ShellAction online_page(Shell *sh, const ShellSession *ss, UiDrawList *dl)
{
    shw_title(dl, 8.0F, 6.0F, TITLE_H, shw_col(SHW_TEXT), "PLAY LAN");
    if (back_button(sh, dl, "BACK")) {
        shell_open(sh, SHELL_HOME);
        return SHELL_ACT_NONE;
    }
    const f32 bw = 120.0F, bh = 13.0F, bx = 160.0F - bw * 0.5F;
    f32 y = 34.0F;
    const bool in_room = ss->running && ss->netplay;
    if (in_room) {
        if (shw_button(sh, dl, (UiRect){ bx, y, bw, bh }, "OPEN THE ROOM", true)) shell_open(sh, SHELL_ROOM);
        y += bh + 1.5F;
        ctext(dl, 160.0F, y, 2.8F, shw_col(SHW_DIM), "YOU ARE IN A ROOM: LEAVE IT TO HOST OR JOIN ANOTHER");
        y += 8.0F;
    }
    struct { const char *label, *what; ShellScreen to; } e[] = {
        { "HOST A ROOM", "THIS COMPUTER IS THE ROOM: FRIENDS JOIN ITS ADDRESS", SHELL_HOSTROOM },
        { "JOIN A ROOM", "BY THE HOST'S ADDRESS (LAN, VPN OR A FORWARDED PORT)", SHELL_JOINROOM },
    };
    for (s32 i = 0; i < (s32)(sizeof e / sizeof e[0]); i++) {
        if (shw_button(sh, dl, (UiRect){ bx, y, bw, bh }, e[i].label, !in_room)) {
            sh->fail[0] = 0;
            shell_open(sh, e[i].to);
        }
        y += bh + 1.0F;
        ctext(dl, 160.0F, y, 2.7F, shw_col(SHW_DIM), e[i].what);
        y += 7.0F;
    }
    if (!ss->can_play) ctext(dl, 160.0F, y + 11.0F, 3.0F, shw_col(SHW_BAD), "ADD A GAME TO THE LIBRARY TO PLAY ON LAN");
    ctext(dl, 160.0F, 160.0F, 2.6F, shw_col(SHW_FAINT), "EVERY PLAYER SIMULATES THE WHOLE MATCH (ROLLBACK): THE ROOM ONLY FORWARDS INPUTS");
    return SHELL_ACT_NONE;
}

// --- HOST A ROOM --------------------------------------------------------------------------------------

ShellAction host_page(Shell *sh, const ShellSession *ss, UiDrawList *dl)
{
    shw_title(dl, 8.0F, 6.0F, TITLE_H, shw_col(SHW_TEXT), "HOST A ROOM");
    if (back_button(sh, dl, "BACK")) {
        shell_open(sh, SHELL_ONLINE);
        return SHELL_ACT_NONE;
    }
    const bool busy = ss->running && ss->netplay;
    const f32 x = 60.0F, w = 200.0F;
    shw_text_fit(dl, x, 18.0F, w, 3.0F, shw_col(SHW_DIM), "THIS COMPUTER IS THE ROOM: FRIENDS JOIN ITS ADDRESS, SHOWN ON THE NEXT SCREEN");
    f32 y = 30.0F;
    const s32 port = atoi(sh->host_port);
    const bool port_ok = port >= 1024 && port <= 65535;
    shw_textfield(sh, dl, (UiRect){ x, y, 60.0F, 8.0F }, "UDP PORT", sh->host_port, sizeof sh->host_port);
    shw_text_fit(dl, x + 64.0F, y + 2.5F, w - 64.0F, 2.7F, shw_col(SHW_FAINT), "THE NEXT FREE ONE IS USED IF IT IS TAKEN");
    y += 13.0F;
    shw_password(sh, dl, (UiRect){ x, y, w, 8.0F }, "PASSWORD (OPTIONAL)", sh->host_pw, sizeof sh->host_pw);
    y += 11.0F;
    char v[24];
    snprintf(v, sizeof v, "%d", (int)sh->conn.players);
    s32 d = shw_cycler(sh, dl, (UiRect){ x, y, w, 7.0F }, "MAX PLAYERS", v);
    if (d) {
        sh->conn.players = (sh->conn.players - 2 + d + 3) % 3 + 2;   // 2..4
        sh->ls->room_players = sh->conn.players;
        sh->settings.dirty = true;
    }
    y += 8.0F;
    snprintf(v, sizeof v, "%d", (int)sh->ls->host_specs);
    d = shw_cycler(sh, dl, (UiRect){ x, y, w, 7.0F }, "MAX SPECTATORS", v);
    if (d) {
        sh->ls->host_specs = (sh->ls->host_specs + d + HOST_SPECS_MAX + 1) % (HOST_SPECS_MAX + 1);
        sh->settings.dirty = true;
    }
    y += 8.0F;
    if (ss->nthemes) {
        shw_theme_cycler(sh, ss, dl, (UiRect){ x, y, w, 7.0F });   // the room's first theme
        y += 8.0F;
    }
    y += 2.0F;
    if (shw_button(sh, dl, (UiRect){ x, y, w, 10.0F }, "START HOSTING", !busy && ss->can_play && port_ok)) {
        ShellConnect *c = &sh->conn;
        c->create = true;
        c->server[0] = 0;
        snprintf(c->password, sizeof c->password, "%s", sh->host_pw);
        c->specs = sh->ls->host_specs;
        c->port = port;
        if (port != sh->ls->host_port) sh->ls->host_port = port, sh->settings.dirty = true;
        begin_connect(sh);
        return SHELL_ACT_CONNECT;
    }
    y += 13.0F;
    if (!port_ok) shw_text(dl, x, y, 3.0F, shw_col(SHW_BAD), "THE PORT IS A NUMBER FROM 1024 TO 65535"), y += 5.0F;
    if (!ss->can_play) shw_text(dl, x, y, 3.0F, shw_col(SHW_BAD), "ADD A GAME TO THE LIBRARY TO PLAY ON LAN"), y += 5.0F;
    if (busy) shw_text(dl, x, y, 3.0F, shw_col(SHW_DIM), "YOU ARE IN A ROOM: LEAVE IT FIRST"), y += 5.0F;
    fail_box(sh, dl, x, y, w);
    ctext(dl, 160.0F, 160.0F, 2.6F, shw_col(SHW_FAINT), "THE FIRST TIME, YOUR FIREWALL MAY ASK WHETHER SMASHENGINE MAY ACCEPT CONNECTIONS: ALLOW IT");
    return SHELL_ACT_NONE;
}

// --- JOIN A ROOM --------------------------------------------------------------------------------------

ShellAction join_page(Shell *sh, const ShellSession *ss, UiDrawList *dl)
{
    shw_title(dl, 8.0F, 6.0F, TITLE_H, shw_col(SHW_TEXT), "JOIN A ROOM");
    if (back_button(sh, dl, "BACK")) {
        shell_open(sh, SHELL_ONLINE);
        return SHELL_ACT_NONE;
    }
    const bool busy = ss->running && ss->netplay;
    const f32 x = 60.0F, w = 200.0F;
    f32 y = 30.0F;
    shw_text_fit(dl, x, 18.0F, w, 3.0F, shw_col(SHW_DIM), "THE ADDRESS THE HOST'S ROOM SCREEN SHOWS (THE SAME KIND OF NETWORK AS YOURS)");
    shw_textfield(sh, dl, (UiRect){ x, y, w, 8.0F }, "HOST ADDRESS (HOST[:PORT])", sh->join_addr, sizeof sh->join_addr);
    y += 9.5F;
    f32 rx = x;   // the recent hosts, one press each
    for (s32 i = 0; i < JOIN_RECENT; i++) {
        const char *r = sh->ls->join_recent[i];
        if (!r[0]) continue;
        f32 bw = shw_text_w(r, 2.8F) + 6.0F;
        if (bw > 98.0F) bw = 98.0F;
        if (rx + bw > x + w) break;
        if (shw_button(sh, dl, (UiRect){ rx, y, bw, 6.0F }, r, !busy)) snprintf(sh->join_addr, sizeof sh->join_addr, "%s", r);
        rx += bw + 2.0F;
    }
    y += 13.0F;
    shw_password(sh, dl, (UiRect){ x, y, w, 8.0F }, "PASSWORD (IF THE ROOM HAS ONE)", sh->join_pw, sizeof sh->join_pw);
    y += 12.0F;
    const bool ready = sh->join_addr[0] != 0;
    if (shw_button(sh, dl, (UiRect){ x, y, w, 10.0F }, "JOIN", !busy && ready && ss->can_play)) {
        ShellConnect *c = &sh->conn;
        c->create = false;
        snprintf(c->server, sizeof c->server, "%s", sh->join_addr);
        snprintf(c->password, sizeof c->password, "%s", sh->join_pw);
        begin_connect(sh);
        return SHELL_ACT_CONNECT;
    }
    y += 13.0F;
    shw_text_fit(dl, x, y, w, 2.8F, shw_col(SHW_FAINT), "A ROOM ALREADY PLAYING: YOU WATCH IT, THEN TAKE A SEAT AT ITS NEXT CHARACTER SELECT");
    y += 6.0F;
    if (!ss->can_play) shw_text(dl, x, y, 3.0F, shw_col(SHW_BAD), "ADD A GAME TO THE LIBRARY TO PLAY ON LAN"), y += 5.0F;
    if (busy) shw_text(dl, x, y, 3.0F, shw_col(SHW_DIM), "YOU ARE IN A ROOM: LEAVE IT FIRST"), y += 5.0F;
    fail_box(sh, dl, x, y, w);
    return SHELL_ACT_NONE;
}

// --- the room screen ------------------------------------------------------------------------------------

static void copy_text(Shell *sh, const char *what, const char *s)
{
    char m[200];
    if (SDL_SetClipboardText(s)) snprintf(m, sizeof m, "COPIED %s", what);
    else snprintf(m, sizeof m, "COULD NOT COPY (%s)", SDL_GetError());
    shell_message(sh, m);
}

// A row of the addresses to share: its kind, the address, a copy button.
static void addr_row(Shell *sh, UiDrawList *dl, f32 x, f32 y, f32 w, const char *kind, u32 kcol, const char *addr, s32 i)
{
    shw_text_fit(dl, x + 2.0F, y + 1.6F, 30.0F, 3.0F, kcol, kind);
    shw_text_fit(dl, x + 33.0F, y + 1.4F, w - 33.0F - 21.0F, 3.6F, shw_col(SHW_TEXT), addr);
    char lab[24];
    snprintf(lab, sizeof lab, "COPY %d", (int)i + 1);
    if (shw_button(sh, dl, (UiRect){ x + w - 19.0F, y, 19.0F, 6.5F }, lab, true)) copy_text(sh, addr, addr);
}

static void fmt_ms(char *out, size_t n, const ShellRoomMember *m)
{
    if (m->me) out[0] = 0;
    else if (m->ping_ms >= 0.0F && m->jitter_ms >= 0.0F) snprintf(out, n, "%.0f MS  JIT %.0f", (double)m->ping_ms, (double)m->jitter_ms);
    else if (m->ping_ms >= 0.0F) snprintf(out, n, "%.0f MS", (double)m->ping_ms);   // (before the room plays: its leg, no jitter yet)
    else if (m->heard_s >= 0.0F && m->heard_s > 2.5F) snprintf(out, n, "SILENT %.0f S", (double)m->heard_s);
    else snprintf(out, n, "- MS");
}

ShellAction room_page(Shell *sh, const ShellSession *ss, UiDrawList *dl)
{
    ShellAction act = SHELL_ACT_NONE;
    const ShellRoomView *rv = ss->room_view;
    const bool in_room = ss->running && ss->netplay && rv;
    char t[96];
    snprintf(t, sizeof t, "ROOM %s", ss->room && ss->room[0] ? ss->room : "");
    shw_title(dl, 8.0F, 6.0F, TITLE_H, shw_col(SHW_TEXT), in_room ? t : "ROOM");
    if (back_button(sh, dl, "BACK")) {
        shell_open(sh, in_room ? SHELL_HOME : SHELL_ONLINE);
        return act;
    }
    if (!in_room) {
        ctext(dl, 160.0F, 60.0F, 3.6F, shw_col(SHW_DIM), "NOT IN A ROOM");
        if (shw_button(sh, dl, (UiRect){ 110.0F, 70.0F, 100.0F, 11.0F }, "PLAY LAN", true)) shell_open(sh, SHELL_ONLINE);
        return act;
    }
    {   // netplay's one line (lobby progress), upper-cased
        char st[200];
        size_t i = 0;
        const char *s = ss->status ? ss->status : "";
        for (; s[i] && i + 1 < sizeof st; i++) st[i] = (char)(s[i] >= 'a' && s[i] <= 'z' ? s[i] - 32 : s[i]);
        st[i] = 0;
        shw_text_fit(dl, 8.0F, 17.0F, 250.0F, 3.0F, shw_col(SHW_DIM), st);
    }
    // left: how others get in
    const f32 lx = 8.0F, lw = 148.0F, top = 25.0F;
    shw_frame(dl, (UiRect){ lx, top, lw, 128.0F }, shw_col(SHW_PANEL), shw_col(SHW_FRAME));
    f32 y = top + 3.0F;
    s32 copies = 0;
    if (rv->hosting) {
        if (sh->now_ns - sh->addrs_ns > 5000000000ull || !sh->addrs_ns) {
            sh->naddrs = netaddr_list(sh->addrs, (s32)(sizeof sh->addrs / sizeof sh->addrs[0]));
            sh->addrs_ns = sh->now_ns ? sh->now_ns : 1;
        }
        shw_text(dl, lx + 3.0F, y, 3.4F, shw_col(SHW_TEXT), "ADDRESSES TO SHARE");
        y += 6.0F;
        bool any_public = false;
        for (s32 i = 0; i < sh->naddrs && i < 7; i++) {
            char a[40];
            snprintf(a, sizeof a, "%s:%u", sh->addrs[i].ip, (unsigned)rv->port);
            const NetAddrKind k = sh->addrs[i].kind;
            any_public |= k == NETADDR_PUBLIC;
            addr_row(sh, dl, lx + 2.0F, y, lw - 4.0F, k == NETADDR_PUBLIC ? "PUBLIC *" : netaddr_kind_name(k),
                     k == NETADDR_LAN ? shw_col(SHW_GOOD) : k == NETADDR_PUBLIC ? shw_col(SHW_ACCENT) : shw_col(SHW_DIM), a, copies++);
            y += 7.5F;
        }
        if (!sh->naddrs) shw_text(dl, lx + 3.0F, y, 3.0F, shw_col(SHW_BAD), "NO NETWORK ADAPTER IS UP"), y += 6.0F;
        y += 1.0F;
        char hint[220];
        shw_wrapped(dl, lx + 3.0F, y, lw - 6.0F, 2.6F, shw_col(SHW_FAINT),
                    "LAN: SAME HOME NETWORK. HAMACHI, TAILSCALE, ZEROTIER, RADMIN, VPN: FRIENDS ON THE SAME VPN NETWORK.", 2);
        y += 8.0F;
        snprintf(hint, sizeof hint, "%sOVER THE INTERNET WITHOUT A VPN: YOUR ROUTER'S PUBLIC ADDRESS, WITH UDP %u FORWARDED TO THIS COMPUTER.",
                 any_public ? "* PUBLIC NEEDS A FORWARDED PORT. " : "", (unsigned)rv->port);
        shw_wrapped(dl, lx + 3.0F, y, lw - 6.0F, 2.6F, shw_col(SHW_FAINT), hint, 3);
        y += 12.0F;
    } else {
        shw_text(dl, lx + 3.0F, y, 3.4F, shw_col(SHW_TEXT), "JOINED");
        y += 6.0F;
        if (rv->dialed) shw_text_fit(dl, lx + 3.0F, y, lw - 6.0F, 3.4F, shw_col(SHW_DIM), rv->dialed);
        y += 7.0F;
    }
    if (ss->room && ss->room[0] && rv->hosting) {
        addr_row(sh, dl, lx + 2.0F, y, lw - 4.0F, "ROOM CODE", shw_col(SHW_DIM), ss->room, copies++);
        y += 8.0F;
    }
    if (rv->password && rv->hosting) shw_text(dl, lx + 3.0F, y, 2.8F, shw_col(SHW_DIM), "THE ROOM HAS A PASSWORD: SHARE IT TOO");

    // right: who is in, with their round trips
    const f32 rx = 164.0F, rw = 148.0F;
    shw_frame(dl, (UiRect){ rx, top, rw, 128.0F }, shw_col(SHW_PANEL), shw_col(SHW_FRAME));
    s32 np_ = 0, ns = 0;
    for (s32 i = 0; i < rv->nmembers; i++) np_ += !rv->m[i].spectator, ns += rv->m[i].spectator;
    y = top + 3.0F;
    for (s32 pass = 0; pass < 2; pass++) {
        char h[64];
        if (pass == 0) snprintf(h, sizeof h, "PLAYERS %d / %d", (int)np_, (int)rv->cap);
        else if (rv->specs_max >= 0) snprintf(h, sizeof h, "SPECTATORS %d / %d", (int)ns, (int)rv->specs_max);
        else snprintf(h, sizeof h, "SPECTATORS %d", (int)ns);
        shw_text(dl, rx + 3.0F, y, 3.4F, shw_col(SHW_TEXT), h);
        y += 6.0F;
        s32 shown = 0;
        for (s32 i = 0; i < rv->nmembers; i++) {
            const ShellRoomMember *m = &rv->m[i];
            if (m->spectator != (pass == 1)) continue;
            char who[64], ms[40];
            if (m->spectator) snprintf(who, sizeof who, "S%d", (int)(m->slot - 8 + 1));
            else snprintf(who, sizeof who, "P%d", (int)(m->slot + 1));
            char name[80];
            snprintf(name, sizeof name, "%s  %s%s%s", who, m->host ? "HOST" : "", m->me ? (m->host ? " (YOU)" : "YOU") : "",
                     !m->host && !m->me ? (m->where[0] ? m->where : "PLAYER") : "");
            shw_text_fit(dl, rx + 3.0F, y + 1.4F, 74.0F, 3.4F, m->me ? shw_col(SHW_ACCENT) : shw_col(SHW_TEXT), name);
            fmt_ms(ms, sizeof ms, m);
            shw_text_fit(dl, rx + 79.0F, y + 1.6F, 40.0F, 3.0F, shw_col(SHW_DIM), ms);
            if (rv->hosting && !m->me) {
                char lab[24];
                snprintf(lab, sizeof lab, "KICK %s", who);
                if (shw_button(sh, dl, (UiRect){ rx + rw - 24.0F, y, 22.0F, 6.5F }, lab, true)) {
                    sh->kick_slot = m->slot;
                    act = SHELL_ACT_KICK;
                }
            }
            y += 7.5F;
            shown++;
        }
        if (!shown) shw_text(dl, rx + 5.0F, y + 1.0F, 3.0F, shw_col(SHW_FAINT), pass == 0 ? "NOBODY YET" : "NONE"), y += 6.0F;
        y += 3.0F;
    }
    if (rv->nlinks) {   // a 3-4 player room this app hosts: whether direct links between the joiners would beat the host leg
        shw_text(dl, rx + 3.0F, y, 3.0F, shw_col(SHW_TEXT), "LINKS: THROUGH YOU / DIRECT");
        y += 5.0F;
        for (s32 i = 0; i < rv->nlinks; i++) {
            const ShellRoomLink *l = &rv->links[i];
            char t2[96], via[24], dir[24];
            if (l->via_ms >= 0) snprintf(via, sizeof via, "%d MS", (int)l->via_ms);
            else snprintf(via, sizeof via, "-");
            if (!l->direct_known) snprintf(dir, sizeof dir, "PROBING");
            else if (l->direct_ms < 0) snprintf(dir, sizeof dir, "NO REPLY");
            else snprintf(dir, sizeof dir, "%d MS", (int)l->direct_ms);
            snprintf(t2, sizeof t2, "P%d-P%d  %s / %s", (int)l->a + 1, (int)l->b + 1, via, dir);
            shw_text_fit(dl, rx + 5.0F, y, rw - 8.0F, 2.8F, shw_col(SHW_DIM), t2);
            y += 4.2F;
        }
        y += 1.0F;
    }
    {   // the room's input delay: the host picks it while the room gathers; everyone plays the host's
        char dv[64];
        if (rv->delay_agreed) snprintf(dv, sizeof dv, "%d FRAME%s%s", (int)rv->delay, rv->delay == 1 ? "" : "S", rv->delay_auto ? " (AUTO)" : "");
        else if (!rv->delay_host) snprintf(dv, sizeof dv, "THE HOST'S, AT THE START");
        else if (sh->ls->host_delay) snprintf(dv, sizeof dv, "%d FRAME%s", (int)sh->ls->host_delay, sh->ls->host_delay == 1 ? "" : "S");
        else if (rv->delay > 0) snprintf(dv, sizeof dv, "AUTO (NOW %d)", (int)rv->delay);
        else snprintf(dv, sizeof dv, "AUTO");
        const f32 dy = top + 128.0F - 21.0F;
        if (rv->delay_host && !rv->delay_agreed) {
            s32 d = shw_cycler(sh, dl, (UiRect){ rx + 3.0F, dy, rw - 6.0F, 7.0F }, "INPUT DELAY", dv);
            if (d) {
                sh->ls->host_delay = (sh->ls->host_delay + d + 9) % 9;   // 0 auto, 1..8 frames
                sh->settings.dirty = true;
                act = SHELL_ACT_DELAY;
            }
        } else {
            char t2[96];
            snprintf(t2, sizeof t2, "INPUT DELAY  %s", dv);
            shw_text_fit(dl, rx + 4.0F, dy + 2.0F, rw - 8.0F, 3.0F, shw_col(SHW_DIM), t2);
        }
    }
    if (!rv->started)
        shw_wrapped(dl, rx + 3.0F, top + 128.0F - 12.0F, rw - 6.0F, 2.6F, shw_col(SHW_FAINT),
                    rv->hosting ? "THE ROOM STARTS WHEN IT IS FULL, OR WHEN YOU START IT. AUTO DELAY: FROM THE ROUND TRIPS AT THE START."
                                : "WAITING FOR THE HOST TO START THE ROOM. ITS INPUT DELAY IS EVERYONE'S.", 2);

    // the host's controls, or the way out
    const f32 by = 157.0F, bh = 9.0F;
    if (rv->hosting) {
        if (shw_button(sh, dl, (UiRect){ 8.0F, by, 70.0F, bh }, "START NOW", rv->can_start)) act = SHELL_ACT_START_ROOM;
        if (shw_button(sh, dl, (UiRect){ 82.0F, by, 70.0F, bh }, "CLOSE ROOM", true)) act = SHELL_ACT_LEAVE;
    } else if (shw_button(sh, dl, (UiRect){ 8.0F, by, 70.0F, bh }, "LEAVE ROOM", true)) {
        act = SHELL_ACT_LEAVE;
    }
    if (ss->playing && shw_button(sh, dl, (UiRect){ 242.0F, by, 70.0F, bh }, "RESUME", true)) act = SHELL_ACT_RESUME;
    return act;
}

// --- the on-screen keyboard ---------------------------------------------------------------------------

#define OSK_COLS 10
#define OSK_ROWS 5
static const char *const kOskRows[OSK_ROWS - 1] = { "1234567890", "qwertyuiop", "asdfghjkl:", "zxcvbnm.-_" };
enum { OSK_SHIFT, OSK_SPACE, OSK_DEL, OSK_DONE };
static const struct { s32 from, to; const char *label; } kOskLast[4] = {
    { 0, 2, "SHIFT" }, { 3, 5, "SPACE" }, { 6, 7, "DEL" }, { 8, 9, "DONE" },
};
static const f32 OSK_X = 70.0F, OSK_Y = 116.0F, OSK_CW = 18.0F, OSK_CH = 9.0F;

static UiRect osk_panel(void) { return (UiRect){ OSK_X - 3.0F, OSK_Y - 7.0F, OSK_COLS * OSK_CW + 6.0F, OSK_ROWS * OSK_CH + 9.0F }; }

// The key a cell is in: the last row's wide keys by their range, else the character's.
static s32 osk_last_key(s32 col)
{
    for (s32 k = 0; k < 4; k++)
        if (col >= kOskLast[k].from && col <= kOskLast[k].to) return k;
    return 0;
}
static UiRect osk_cell(s32 row, s32 col)
{
    if (row == OSK_ROWS - 1) {
        s32 k = osk_last_key(col);
        return (UiRect){ OSK_X + (f32)kOskLast[k].from * OSK_CW + 0.5F, OSK_Y + (f32)row * OSK_CH + 0.5F,
                         (f32)(kOskLast[k].to - kOskLast[k].from + 1) * OSK_CW - 1.0F, OSK_CH - 1.0F };
    }
    return (UiRect){ OSK_X + (f32)col * OSK_CW + 0.5F, OSK_Y + (f32)row * OSK_CH + 0.5F, OSK_CW - 1.0F, OSK_CH - 1.0F };
}

static void osk_press(Shell *sh, s32 row, s32 col)
{
    if (row == OSK_ROWS - 1) {
        switch (osk_last_key(col)) {
        case OSK_SHIFT: sh->osk_shift = !sh->osk_shift; break;
        case OSK_SPACE: strncat(sh->typed, " ", sizeof sh->typed - strlen(sh->typed) - 1); break;
        case OSK_DEL: sh->backspace++; break;
        default: sh->enter = true; break;
        }
        return;
    }
    char c = kOskRows[row][col];
    if (sh->osk_shift && c >= 'a' && c <= 'z') c = (char)(c - 32);
    size_t n = strlen(sh->typed);
    if (n + 1 < sizeof sh->typed) sh->typed[n] = c, sh->typed[n + 1] = 0;
}

void shell_osk_input(Shell *sh)
{
    if (sh->editing < 0) return;
    // a pad (or the driver) moves over the keys; A presses one, B closes the keyboard (and ends the typing)
    if (sh->nav_dy) sh->osk_y = ((sh->osk_y + sh->nav_dy) % OSK_ROWS + OSK_ROWS) % OSK_ROWS;
    if (sh->nav_dx && sh->osk_y == OSK_ROWS - 1) sh->osk_x = kOskLast[(osk_last_key(sh->osk_x) + sh->nav_dx + 4) % 4].from;   // (key by key)
    else if (sh->nav_dx) sh->osk_x = (sh->osk_x + sh->nav_dx + OSK_COLS) % OSK_COLS;
    if (sh->osk_y == OSK_ROWS - 1) sh->osk_x = kOskLast[osk_last_key(sh->osk_x)].from;   // (the wide keys: their first cell)
    sh->nav_dx = sh->nav_dy = 0;
    if (sh->accept) osk_press(sh, sh->osk_y, sh->osk_x);
    if (sh->back) sh->enter = true;
    sh->accept = sh->back = false;
    if (sh->clicked && shw_hovered(sh, osk_panel())) {   // the mouse on a key: that key (and the click is the keyboard's)
        for (s32 r = 0; r < OSK_ROWS; r++)
            for (s32 c = 0; c < OSK_COLS; c++)
                if (shw_hovered(sh, osk_cell(r, c))) {
                    sh->osk_x = c, sh->osk_y = r;
                    osk_press(sh, r, c);
                    r = OSK_ROWS;
                    break;
                }
        sh->clicked = false;
    }
}

void shell_osk_draw(Shell *sh, UiDrawList *dl)
{
    if (sh->editing < 0) return;
    const UiRect p = osk_panel();
    shw_frame(dl, p, shw_col(SHW_PANEL), shw_col(SHW_FRAME));
    shw_text(dl, p.x + 3.0F, p.y + 1.8F, 2.6F, shw_col(SHW_FAINT), "A: TYPE   B: DONE   (OR THE KEYBOARD)");
    for (s32 r = 0; r < OSK_ROWS; r++)
        for (s32 c = 0; c < OSK_COLS; c++) {
            if (r == OSK_ROWS - 1 && c != kOskLast[osk_last_key(c)].from) continue;
            const UiRect k = osk_cell(r, c);
            const bool at = r == sh->osk_y && (r == OSK_ROWS - 1 ? osk_last_key(c) == osk_last_key(sh->osk_x) : c == sh->osk_x);
            const bool lit = r == OSK_ROWS - 1 && osk_last_key(c) == OSK_SHIFT && sh->osk_shift;
            shw_frame(dl, k, at ? shw_col(SHW_BTN_FOCUS) : shw_col(SHW_BTN), at ? shw_col(SHW_ACCENT) : lit ? shw_col(SHW_GOOD) : shw_col(SHW_FRAME));
            char lab[8];
            if (r == OSK_ROWS - 1) snprintf(lab, sizeof lab, "%s", kOskLast[osk_last_key(c)].label);
            else {
                char ch = kOskRows[r][c];
                if (sh->osk_shift && ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
                lab[0] = ch, lab[1] = 0;
            }
            const f32 h = 3.6F;
            shw_text(dl, k.x + (k.w - shw_text_w(lab, h)) * 0.5F, k.y + (k.h - h) * 0.5F, h, at ? shw_col(SHW_ACCENT) : shw_col(SHW_TEXT), lab);
        }
}

