// ult_rng.c — the game's own random streams (research/ultimate/status_interpreter.md section 55m, claim ult.rng.streams).
//
// app::sv_math::rand / randf draw from one of nine xorshift128 states picked by the caller's hash (probes/switch/NOTES.md "RNG"). All nine start the match on the SAME state, the
// MT-style init of the match seed (x = A (s ^ s >> 30), then each next word A (prev ^ prev >> 30) + 1, + 2, + 3 with A = 1812433253): the states the probe's trace logs at tick 0 are the
// probe's own splitmix values, which the game overwrites when the match starts (a memory dump at tick 1 and a write watch on the weapon stream showed it), which is why earlier
// attempts to replay the draws from the logged states found no match. The streams the sim models are the fighter's (index 1), the weapon's (2) and the default one (0, every hash
// the game does not name); each is stored as its draw count only (UltWorld.rng_n), the state is the init stepped that many times (a cache keeps the last step, so a draw is O(1);
// a rollback to an earlier count recomputes from the init). The other six streams (stage, ai, enemy, item, sound, camera) keep the engine's gameplay RNG.
// ref: main+0x2275300 app::sv_math::rand, +0x22756a0 randf (value = word * max * 2^-32)
#include "ult_game.h"
#include "ult_hash.h"

#define ULT_RNG_PROBE_SEED 0x5EED5EEDu   // (the seed the probe gives every recording; a world with seed 0 stands for it, as the trace harness runs with 0)

typedef struct {
    u32 seed, count;
    u32 s[4];
    bool valid;
} RngCache;

static void rng_init(u32 seed, u32 s[4])
{
    u32 p = seed;
    for (int i = 0; i < 4; i++) {
        p = 1812433253u * (p ^ (p >> 30)) + (u32)i;
        s[i] = p;
    }
}

static u32 rng_step(u32 s[4])
{
    u32 t = s[0] ^ (s[0] << 11);
    s[0] = s[1];
    s[1] = s[2];
    s[2] = s[3];
    s[3] = (s[3] ^ (s[3] >> 19)) ^ (t ^ (t >> 8));
    return s[3];
}

// The stream a hash40 key names: 0 default, 1 fighter, 2 weapon; -1 for the six streams the sim does not model.
static int stream_of(u64 key)
{
    static u64 hf, hw, hothers[6];
    if (!hf) {
        hf = ult_h40("fighter");
        hw = ult_h40("weapon");
        hothers[0] = ult_h40("stage");
        hothers[1] = ult_h40("ai");
        hothers[2] = ult_h40("enemy");
        hothers[3] = ult_h40("item");
        hothers[4] = ult_h40("sound");
        hothers[5] = ult_h40("camera");
    }
    if (key == hf) return 1;
    if (key == hw) return 2;
    for (int i = 0; i < 6; i++)
        if (key == hothers[i]) return -1;
    return 0;
}

// The next word of the stream `key` names; false when the sim does not model that stream.
bool ult_game_rand(World *w, u64 key, u32 *out)
{
    int idx = stream_of(key & 0xFFFFFFFFFFull);
    if (idx < 0) return false;
    UltWorld *uw = ult_world(w);
    static RngCache cache[3];
    RngCache *c = &cache[idx];
    u32 seed = w->rules.seed ? w->rules.seed : ULT_RNG_PROBE_SEED;
    u32 n = uw->rng_n[idx];
    if (!c->valid || c->seed != seed || c->count > n) {
        rng_init(seed, c->s);
        c->seed = seed;
        c->count = 0;
        c->valid = true;
    }
    u32 v = 0;
    while (c->count <= n) {   // (count n draws done: the word of draw n is the (n+1)th step)
        v = rng_step(c->s);
        c->count++;
    }
    uw->rng_n[idx] = n + 1;
    *out = v;
    return true;
}
