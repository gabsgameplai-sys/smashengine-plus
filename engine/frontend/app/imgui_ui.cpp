// imgui_ui.cpp — the developer inspector (see imgui_ui.h). Read-only over the FSession.
#include "imgui_ui.h"
#include "debug_ui.h"
#include "shell.h"
#include "css/cssview.h"
#include "labpanel.h"

extern "C" {
#include "sm_path.h"
#include "studio.h"
#include "rhstudio.h"
}

#include <stdio.h>

#ifdef SM_IMGUI

#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_sdl3.h"
#ifdef SM_GPU
#include "imgui_impl_sdlgpu3.h"
#endif

extern "C" {
#include "ssb64_game.h"
#ifdef SM_GPU
#include "gfx_gpu.h"
#endif
}

static bool s_ready;
static GfxDevice *s_gfx;
static bool s_gpu;   // the SDL_GPU renderer backend is in use (else OpenGL 3)

// The renderer backend's per-frame start and the draw of a finished frame. On the gpu backend the draw data is uploaded
// (a copy pass) before the pass opens, then drawn in a colour-only pass over the screen that keeps what is there.
static void backend_new_frame()
{
#ifdef SM_GPU
    if (s_gpu) {
        ImGui_ImplSDLGPU3_NewFrame();
        return;
    }
#endif
    ImGui_ImplOpenGL3_NewFrame();
}

static void backend_draw(ImDrawData *dd)
{
#ifdef SM_GPU
    if (s_gpu) {
        if (!dd || dd->TotalVtxCount <= 0) return;
        SDL_GPUCommandBuffer *cb = gfx_gpu_cmdbuf(s_gfx);
        if (!cb) return;
        ImGui_ImplSDLGPU3_PrepareDrawData(dd, cb);
        GfxPassDesc pd = {};   // load the colour; the UI has no depth
        pd.no_depth = true;
        if (gfx_pass_begin(s_gfx, &pd)) {
            ImGui_ImplSDLGPU3_RenderDrawData(dd, cb, gfx_gpu_pass(s_gfx));
            gfx_pass_end(s_gfx);
        }
        return;
    }
#endif
    ImGui_ImplOpenGL3_RenderDrawData(dd);
}

bool imgui_ui_init(SDL_Window *win, GfxDevice *gfx)
{
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr; // no side file: keep the tree clean and the tool stateless
    ImGui::StyleColorsDark();
    ImGui::GetStyle().Alpha = 0.95F;
    {   // The panels' type: the game UI's own Rajdhani SemiBold (data/fonts, OFL), ImGui's built-in font when it is
        // missing. 1.92's dynamic atlas bakes glyphs on first use at size * the framebuffer scale (a high-DPI display
        // stays sharp: sizes are in points) and covers whatever the panels print (ASCII; no symbol fonts are used).
        char path[1100];
        snprintf(path, sizeof path, "%s/fonts/Rajdhani-SemiBold.ttf", sm_data_dir());
        FILE *f = fopen(path, "rb");
        if (f) {
            fclose(f);
            if (!io.Fonts->AddFontFromFileTTF(path, 15.0F)) io.Fonts->AddFontDefault();
        } else {
            SDL_Log("imgui: %s missing; keeping ImGui's default font", path);
        }
    }
    s_gfx = gfx;
    s_gpu = !gfx_backend_is_gl();
    bool ok = false;
#ifdef SM_GPU
    if (s_gpu) {
        ImGui_ImplSDLGPU3_InitInfo ii = {};
        ii.Device = gfx_gpu_device(gfx);
        ii.ColorTargetFormat = gfx_gpu_screen_format(gfx);
        ii.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
        ok = ImGui_ImplSDL3_InitForSDLGPU(win) && ImGui_ImplSDLGPU3_Init(&ii);
    } else
#endif
    {
        ok = ImGui_ImplSDL3_InitForOpenGL(win, gfx_native_context(gfx)) && ImGui_ImplOpenGL3_Init(nullptr);
    }
    if (!ok) {
        SDL_Log("imgui: backend init failed");
        ImGui::DestroyContext();
        return false;
    }
    s_ready = true;
    return true;
}

void imgui_ui_shutdown(void)
{
    if (!s_ready) return;
#ifdef SM_GPU
    if (s_gpu) {
        SDL_WaitForGPUIdle(gfx_gpu_device(s_gfx));
        ImGui_ImplSDLGPU3_Shutdown();
    } else
#endif
    {
        ImGui_ImplOpenGL3_Shutdown();
    }
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    s_ready = false;
}

void imgui_ui_event(const SDL_Event *ev)
{
    if (s_ready) ImGui_ImplSDL3_ProcessEvent(ev);
}

bool imgui_ui_wants_keyboard(void) { return s_ready && ImGui::GetIO().WantCaptureKeyboard; }
bool imgui_ui_wants_text(void) { return s_ready && ImGui::GetIO().WantTextInput; }
bool imgui_ui_wants_mouse(void) { return s_ready && ImGui::GetIO().WantCaptureMouse; }
void imgui_ui_cursor_hidden(bool hidden)
{
    if (!s_ready) return;
    ImGuiIO &io = ImGui::GetIO();
    if (hidden) io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    else io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
}

static const char *kKinNames[KIN_COUNT] = { "self",   "self_ground", "knockback", "knockback_ground", "jostle", "push",
                                            "platform", "wind", "game0", "game1", "game2", "game3" };

static void buttons_str(u32 b, char *out, size_t n)
{
    static const char *names[] = { "A", "B", "X", "Y", "Z", "L", "R", "S", "CU", "CD", "CL", "CR", "DU", "DD" };
    size_t k = 0;
    out[0] = 0;
    for (int i = 0; i < (int)(sizeof names / sizeof names[0]); i++)
        if (b & (1u << i)) k += (size_t)snprintf(out + k, k < n ? n - k : 0, "%s ", names[i]);
    if (!k) snprintf(out, n, "-");
}

static void pad_str(u16 b, char *out, size_t n)
{
    static const char *names[] = { "A", "B", "X", "Y", "Z", "L", "R", "St", "DU", "DD", "DL", "DR", "CU", "CD", "CL", "CR" };
    size_t k = 0;
    out[0] = 0;
    for (int i = 0; i < 16; i++)
        if (b & (1u << i)) k += (size_t)snprintf(out + k, k < n ? n - k : 0, "%s ", names[i]);
    if (!k) snprintf(out, n, "-");
}

static const char *line_str(s32 l, char *buf, size_t n)
{
    if (l < 0) return "-";
    snprintf(buf, n, "%d", (int)l);
    return buf;
}

// A spawned entity (projectile, item): one line under the fighters, its owner through Link.owner
// (fsession_attacker_port: the port its hits score for).
static void article_panel(const World *w, s32 i)
{
    const Entity *e = &w->entities[i];
    const GameModule *g = entity_game(w, e);
    int nhb = 0;
    for (u32 k = 0; k < SM_HITBOXES; k++) nhb += e->hit.hb[k].state != SM_HB_OFF;
    ImGui::BulletText("#%d %s article %u  owner P%d  state %d f%u  pos (%.2f, %.2f)  vel (%.2f, %.2f)  hitboxes %d", (int)i,
                      g ? g->name : "?", (unsigned)e->link.serial, (int)fsession_attacker_port(w, i) + 1, (int)e->sm.id,
                      (unsigned)e->sm.frame, (double)e->posture.pos.x, (double)e->posture.pos.y, (double)e->kin.ch[KIN_SELF].x,
                      (double)e->kin.ch[KIN_SELF].y, nhb);
}

static void entity_panel(const World *w, s32 i)
{
    const Entity *e = &w->entities[i];
    if (e->kind == SM_KIND_ARTICLE || e->kind == SM_KIND_ITEM) {
        article_panel(w, i);
        return;
    }
    if (!fsession_body_entity(e)) return;   // a freed article slot
    char hdr[96], buf[128];
    snprintf(hdr, sizeof hdr, "#%d P%d %s  %s (%d) f%u###ent%d", (int)i, (int)e->fighter.port + 1,
             entity_char(w, e) ? entity_char(w, e)->name : "?", entity_state(w, e) ? entity_state(w, e)->name : "?", (int)e->sm.id,
             (unsigned)e->sm.frame, (int)i);
    if (!ImGui::CollapsingHeader(hdr, ImGuiTreeNodeFlags_DefaultOpen)) return;
    ImGui::PushID((int)i);
    const Posture &p = e->posture;
    ImGui::Text("game %s  situation %s  facing %+d  scale %.3f", entity_game(w, e) ? entity_game(w, e)->name : "?",
                e->situation == SM_GROUND ? "ground" : e->situation == SM_AIR ? "air" : "ledge", (int)p.facing, (double)p.scale);
    ImGui::Text("pos      (%.3f, %.3f, %.3f)", (double)p.pos.x, (double)p.pos.y, (double)p.pos.z);
    ImGui::Text("pos_prev (%.3f, %.3f, %.3f)", (double)p.pos_prev.x, (double)p.pos_prev.y, (double)p.pos_prev.z);
    ImGui::Text("jumps %d  fastfall %d  percent %.1f  hitlag %d  hitstun %d", (int)e->fighter.jumps_used, (int)e->fighter.fastfall,
                (double)e->fighter.percent, (int)e->fighter.hitlag, (int)e->fighter.hitstun);
    if (ImGui::TreeNodeEx("velocity channels", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::BeginTable("kin", 4, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("channel");
            ImGui::TableSetupColumn("x");
            ImGui::TableSetupColumn("y");
            ImGui::TableSetupColumn("z");
            ImGui::TableHeadersRow();
            for (int k = 0; k < KIN_COUNT; k++) {
                Vec3 v = e->kin.ch[k];
                bool on = (e->kin.enabled >> k) & 1u;
                if (v.x == 0.0F && v.y == 0.0F && v.z == 0.0F && !on) continue;
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::Text("%s%s", kKinNames[k], on ? " *" : "");
                ImGui::TableNextColumn();
                ImGui::Text("%9.4f", (double)v.x);
                ImGui::TableNextColumn();
                ImGui::Text("%9.4f", (double)v.y);
                ImGui::TableNextColumn();
                ImGui::Text("%9.4f", (double)v.z);
            }
            ImGui::EndTable();
        }
        ImGui::TreePop();
    }
    if (ImGui::TreeNode("input")) {
        const InputState &in = e->input;
        buttons_str(in.raw.buttons, buf, sizeof buf);
        ImGui::Text("raw   stick (%d, %d)  c (%d, %d)  buttons %s", in.raw.stick_x, in.raw.stick_y, in.raw.cstick_x,
                    in.raw.cstick_y, buf);
        ImGui::Text("stick (%d, %d)  prev (%d, %d)", (int)in.stick_x, (int)in.stick_y, (int)in.stick_prev_x, (int)in.stick_prev_y);
        buttons_str(in.hold, buf, sizeof buf);
        ImGui::Text("hold %s", buf);
        buttons_str(in.tap, buf, sizeof buf);
        ImGui::Text("tap  %s", buf);
        ImGui::TreePop();
    }
    if (ImGui::TreeNode("collision")) {
        const CollState &c = e->coll;
        char a[16], b[16], d[16], f[16], g[16], h[16];
        ImGui::Text("floor %s  ceil %s  lwall %s  rwall %s  cliff %s  ignore %s", line_str(c.floor_line, a, 16),
                    line_str(c.ceil_line, b, 16), line_str(c.lwall_line, d, 16), line_str(c.rwall_line, f, 16),
                    line_str(c.cliff_line, g, 16), line_str(c.ignore_line, h, 16));
        ImGui::Text("floor normal (%.3f, %.3f)  flags 0x%x  material %u  floor_dist %.3f", (double)c.floor_normal.x,
                    (double)c.floor_normal.y, (unsigned)c.floor_flags, (unsigned)c.floor_material, (double)c.floor_dist);
        ImGui::Text("masks prev 0x%x curr 0x%x stat 0x%x", (unsigned)c.mask_prev, (unsigned)c.mask_curr, (unsigned)c.mask_stat);
        ImGui::Text("diamond top %.1f bottom %.1f side_y %.1f left %.1f right %.1f", (double)c.diamond.top, (double)c.diamond.bottom,
                    (double)c.diamond.side_y, (double)c.diamond.left, (double)c.diamond.right);
        ImGui::Text("ledge probe (%.1f, %.1f)", (double)c.cliffcatch.x, (double)c.cliffcatch.y);
        ImGui::TreePop();
    }
    if (ImGui::TreeNode("animation")) {
        ImGui::Text("clip %s  time %.3f  rate %.3f  ended %d  looped %d", e->anim.clip && world_clip(w, e->anim.clip)->name ? world_clip(w, e->anim.clip)->name : "-",
                    (double)e->anim.time, (double)e->anim.rate, (int)e->anim.ended, (int)e->anim.looped);
        if (e->game == SM_GAME_SSB64) {
            const SSB64Ext *x = (const SSB64Ext *)e->game_ext;
            ImGui::Text("ssb64: motion %d  anim_frame %.3f  speed %.3f  clip_time %.3f  flags 0x%x", (int)x->motion_id,
                        (double)x->anim_frame, (double)x->anim_speed, (double)x->clip_time, (unsigned)x->anim_flags);
            ImGui::Text("transn (%.2f, %.2f, %.2f)  tap/hold x %u/%u y %u/%u  since Z %d", (double)x->transn.x, (double)x->transn.y,
                        (double)x->transn.z, x->tap_stick_x, x->hold_stick_x, x->tap_stick_y, x->hold_stick_y, (int)x->tics_since_last_z);
            ImGui::Text("control_disable %d  cliffcatch_wait %d  body %u/%u", (int)x->is_control_disable, (int)x->cliffcatch_wait,
                        (unsigned)e->hit.body.state, (unsigned)e->hit.body.timed);
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
}

// The F3 panel with the room's first theme dropdown (the shell's LocalSettings.theme; saved when it changes).
static void theme_panel(InspectorCtl *ctl, Shell *shell)
{
    if (debug_ui_panel(&ctl->show, &ctl->hide_shell, &shell->show_panels, &shell->fake, &shell->np, shell->theme_names, shell->ntheme_names,
                       shell->ls->theme, sizeof shell->ls->theme, &shell->debug_games))
        shell->settings.dirty = true;
}

void imgui_ui_frame(const FSession *s, const PadFrame *last_input, InspectorCtl *ctl, Shell *shell)
{
    if (!s_ready) return;
    backend_new_frame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    if (!s || rhstudio_is_open() || bumperstudio_is_open() || skinstudio_is_open() || portraitstudio_is_open() || posestudio_is_open() || lookstudio_is_open() || artstudio_is_open()) {   // a studio covers the window
        if (rhstudio_is_open()) rhstudio_frame();
        else if (bumperstudio_is_open()) bumperstudio_frame();
        else if (artstudio_is_open()) artstudio_frame();
        else if (portraitstudio_is_open()) portraitstudio_frame();
        else if (posestudio_is_open()) posestudio_frame();
        else if (lookstudio_is_open()) lookstudio_frame();
        else if (skinstudio_is_open()) skinstudio_frame();
        else if (ctl->show) theme_panel(ctl, shell);   // (no session: the shell alone)
        if (silab_is_open()) silab_frame();   // (the silhouette lab floats over a studio too)
        ImGui::Render();
        backend_draw(ImGui::GetDrawData());
        return;
    }
    const SessionContent *c = s->content;
    if (silab_is_open()) silab_frame();
    if (ctl->show) theme_panel(ctl, shell);
    if (ctl->show) {
        ImGui::SetNextWindowPos(ImVec2(10, 40), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(470, 620), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(0.9F);
        if (ImGui::Begin("Inspector (F3)", &ctl->show)) {
            ImGui::Text("tick %llu  %s  %.0f fps", (unsigned long long)s->st.tick,
                        s->st.phase == SESSION_MATCH ? "match" : s->st.phase == SESSION_LOADING ? "loading" : s->st.phase == SESSION_EVENT ? "special event" : "character select",
                        (double)ImGui::GetIO().Framerate);
            ImGui::Checkbox("pause (F5)", &ctl->paused);
            ImGui::SameLine();
            ImGui::Checkbox("CSS panel", &ctl->css_panel);
            ImGui::SameLine();
            if (ImGui::Button("Skin studio")) ctl->skin_studio = true;
            ImGui::SameLine();
            ImGui::BeginDisabled(!ctl->paused);
            if (ImGui::Button("step (F6)")) ctl->step++;
            ImGui::SameLine();
            if (ImGui::Button("+10")) ctl->step += 10;
            ImGui::EndDisabled();
            ImGui::SliderInt("speed %", &ctl->speed_percent, 5, 200);
            if (ImGui::TreeNode("inputs (PadFrame, this tick)")) {
                for (int i = 0; i < SESSION_MAX_PLAYERS; i++) {
                    char b[96];
                    pad_str(last_input[i].buttons, b, sizeof b);
                    ImGui::Text("P%d stick (%4d,%4d) c (%4d,%4d) l %3u r %3u  %s", i + 1, last_input[i].sx, last_input[i].sy,
                                last_input[i].cx, last_input[i].cy, last_input[i].l, last_input[i].r, b);
                }
                ImGui::TreePop();
            }
            if (s->st.phase == SESSION_MATCH && ImGui::CollapsingHeader("focus camera", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Checkbox("on", &ctl->focus_cam);
                ImGui::SameLine();
                for (int p = 0; p < 4; p++) {
                    char lb[8];
                    snprintf(lb, sizeof lb, "P%d", p + 1);
                    ImGui::SameLine();
                    ImGui::RadioButton(lb, &ctl->focus_port, p);
                }
                ImGui::SliderFloat("longitude", &ctl->focus_lon, -180.0F, 180.0F, "%.0f deg");
                ImGui::SliderFloat("latitude", &ctl->focus_lat, -89.0F, 89.0F, "%.0f deg");
                ImGui::SliderFloat("distance", &ctl->focus_dist, 0.3F, 12.0F, "%.2f heights", ImGuiSliderFlags_Logarithmic);
                ImGui::SliderFloat("aim height", &ctl->focus_height, -0.5F, 1.5F, "%.2f heights");
                ImGui::SliderFloat("fov", &ctl->focus_fov, 5.0F, 90.0F, "%.0f deg");
                if (ImGui::Button("front")) ctl->focus_lon = 0.0F, ctl->focus_lat = 0.0F;
                ImGui::SameLine();
                if (ImGui::Button("back")) ctl->focus_lon = 180.0F, ctl->focus_lat = 0.0F;
                ImGui::SameLine();
                if (ImGui::Button("left")) ctl->focus_lon = -90.0F, ctl->focus_lat = 0.0F;
                ImGui::SameLine();
                if (ImGui::Button("right")) ctl->focus_lon = 90.0F, ctl->focus_lat = 0.0F;
                ImGui::SameLine();
                if (ImGui::Button("top")) ctl->focus_lat = 85.0F;
                ImGui::SameLine();
                if (ImGui::Button("reset")) ctl->focus_lon = 0.0F, ctl->focus_lat = 10.0F, ctl->focus_dist = 4.0F, ctl->focus_height = 0.55F, ctl->focus_fov = 30.0F;
                ImGui::TextDisabled("pause (F5) to hold a pose; right-drag in the window orbits, the wheel zooms");
            }
            if (s->st.phase == SESSION_MATCH) {
                const World &w = s->sim.world;
                ImGui::Text("stage %s  entities %d  rng %08x/%08x  menus.paused %d", c->stages[s->st.desc.stage].label,
                            (int)w.nentities, (unsigned)w.rng.gameplay, (unsigned)w.rng.cosmetic, (int)s->st.menus.paused);
                for (s32 i = 0; i < w.nentities; i++) entity_panel(&w, i);
            } else {
                const MenuState &m = s->st.menus;
                ImGui::Text("css phase %d  stage %d (%s)", (int)m.css_phase, (int)m.stage, c->stages[m.stage].label);
                for (int i = 0; i < SESSION_MAX_PLAYERS; i++)
                    ImGui::Text("P%d active %d ready %d game %s pick %d (%s) costume %d cursor (%.1f, %.1f)", i + 1, m.active[i],
                                m.ready[i], session_game_label(m.game[i]), m.pick[i], c->cells[m.pick[i]].label, m.costume[i],
                                (double)m.cursor_x[i], (double)m.cursor_y[i]);
            }
        }
        ImGui::End();
    }
    cssview_imgui_panel(&ctl->css_panel);
    labpanel_frame(&ctl->lab, s);
    ImGui::Render();
    backend_draw(ImGui::GetDrawData());
}

#else // !SM_IMGUI

bool imgui_ui_init(SDL_Window *, GfxDevice *) { return false; }
void imgui_ui_shutdown(void) {}
void imgui_ui_event(const SDL_Event *) {}
bool imgui_ui_wants_keyboard(void) { return false; }
bool imgui_ui_wants_text(void) { return false; }
bool imgui_ui_wants_mouse(void) { return false; }
void imgui_ui_cursor_hidden(bool) {}
void imgui_ui_frame(const FSession *, const PadFrame *, InspectorCtl *) {}

#endif
