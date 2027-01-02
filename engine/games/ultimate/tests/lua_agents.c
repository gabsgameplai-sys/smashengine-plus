// lua_agents.c — the status interpreter's cache of loaded fighter modules (ult_lua.c find_agent) in a process that plays many fighters,
// as the app does over a session: every fighter loaded after many others still gets its module (the cache used to stop at 16 agents and
// leave every later fighter on its hand port: the Pokemon Trainer's Ivysaur stood in his bind pose for good, playtest 2026-12-05), the
// cache stays within its budget, and a fighter unloaded to make room loads again. SKIPs (77) without the game's modules.
#include "ult_lua.h"
#include "ult_fighters.h"

#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

int main(void)
{
    ult_lua_prewarm("mario");
    if (!ult_lua_loaded("mario")) {
        printf("SKIP: Mario's module does not load (no game modules here)\n");
        return 77;
    }
    // Pyra's match warms Mythra's weapons too: her sword is made as she swaps in, and its agent loaded inside that tick (and its
    // resimulations) when only Pyra's were (research/perf/rollback_pacing.md NET-SOAK)
    ult_lua_prewarm("eflame");
    ult_lua_prewarm_weapons("eflame");
    CHECK(ult_lua_loaded("eflame_esword") && ult_lua_loaded("elight_esword"), "Pyra's match: her sword's agent %d, Mythra's %d",
          (int)ult_lua_loaded("eflame_esword"), (int)ult_lua_loaded("elight_esword"));
    // 40 fighters in kind order (more than the old 16 and the budget of 32), then the Pokemon Trainer's three: each loaded and set up as it comes
    int n = 0, peak = 0;
    for (int k = 0; k < ULT_NKINDS && n < 40; k++) {
        const char *nm = kUltKindNames[k];
        if (!strcmp(nm, "nana") || !strcmp(nm, "pickel") || !strncmp(nm, "pzenigame", 9) || !strcmp(nm, "pfushigisou") || !strcmp(nm, "plizardon")) continue;
        ult_lua_prewarm(nm);
        CHECK(ult_lua_loaded(nm), "%s (the %dth fighter) has no module", nm, n + 1);
        if (ult_lua_agents() > peak) peak = ult_lua_agents();
        n++;
    }
    ult_lua_prewarm("plizardon");   // (and his other two forms with him)
    CHECK(ult_lua_loaded("plizardon") && ult_lua_loaded("pzenigame") && ult_lua_loaded("pfushigisou"), "the Pokemon Trainer's three after %d fighters", n);
    CHECK(peak <= 32, "the cache grew to %d agents", peak);
    ult_lua_prewarm("mario");   // (unloaded long ago: loads again)
    CHECK(ult_lua_loaded("mario"), "Mario again");
    printf("%d fighters, at most %d agents loaded at once: %s\n", n + 3, peak, fails ? "FAIL" : "ok");
    return fails ? 1 : 0;
}
