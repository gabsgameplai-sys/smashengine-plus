// sm4sh_exe.c — see sm4sh_exe.h. Importer code: libc + zlib.
#include "sm4sh_exe.h"

#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "sm4sh_disc.h"

#define RPL_ZLIB 0x08000000u   // section flag: the section's bytes are a u32 inflated size and a zlib stream
#define MAX_KINDS 80

typedef struct { u32 addr, size; u8 *b; } Sect;

static struct {
    struct Sm4shDisc *disc;
    bool update, tried;
    s32 nkinds;
    u32 count[MAX_KINDS];
    u16 *flags[MAX_KINDS];
} s_exe;

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u16 be16(const u8 *p) { return (u16)(p[0] << 8 | p[1]); }

// The loaded program sections (code from 0x02000000, data from 0x10000000), inflated.
static u32 load_sections(const u8 *f, u64 n, Sect *out, u32 max)
{
    if (n < 0x34 || memcmp(f, "\x7F" "ELF", 4) || f[4] != 1 || f[5] != 2) return 0;
    const u32 shoff = be32(f + 0x20);
    const u16 shentsize = be16(f + 0x2E), shnum = be16(f + 0x30);
    u32 ns = 0;
    for (u32 i = 0; i < shnum && ns < max; i++) {
        const u64 h = (u64)shoff + (u64)i * shentsize;
        if (h + 0x28 > n) break;
        const u32 type = be32(f + h + 4), flags = be32(f + h + 8), addr = be32(f + h + 12), off = be32(f + h + 16), size = be32(f + h + 20);
        if (type != 1 || !size || addr < 0x02000000u || addr >= 0x11000000u || (u64)off + size > n) continue;   // SHT_PROGBITS, loaded
        Sect s = { addr, size, NULL };
        if (flags & RPL_ZLIB) {
            if (size < 4) continue;
            uLongf len = be32(f + off);
            s.b = malloc(len ? len : 1);
            if (!s.b || uncompress(s.b, &len, f + off + 4, size - 4) != Z_OK) { free(s.b); continue; }
            s.size = (u32)len;
        } else {
            s.b = malloc(size);
            if (!s.b) continue;
            memcpy(s.b, f + off, size);
        }
        out[ns++] = s;
    }
    return ns;
}

static bool word(const Sect *s, u32 ns, u32 a, u32 *v)
{
    for (u32 i = 0; i < ns; i++)
        if (a >= s[i].addr && a - s[i].addr + 4 <= s[i].size) {
            *v = be32(s[i].b + (a - s[i].addr));
            return true;
        }
    return false;
}

static s32 sext16(u32 v) { return (s32)(s16)(u16)(v & 0xFFFFu); }

// The target of the branch (b / bl, relative) at a; false if it isn't one.
static bool branch(const Sect *s, u32 ns, u32 a, u32 *t)
{
    u32 v;
    if (!word(s, ns, a, &v) || (v >> 26) != 18 || (v & 2)) return false;
    s32 li = (s32)(v & 0x03FFFFFCu);
    if (li & 0x02000000) li -= 0x04000000;
    *t = a + (u32)li;
    return true;
}

// Fighter `k`'s object: jump table entry k -> `bl getter`, the getter `lis r3, hi / addi r3, r3, lo / blr`.
static bool kind_object(const Sect *s, u32 ns, u32 jt, s32 k, u32 *obj)
{
    u32 t, g, w0, w1, w2;
    if (!branch(s, ns, jt + 4u * (u32)k, &t) || !branch(s, ns, t, &g)) return false;
    if (!word(s, ns, g, &w0) || !word(s, ns, g + 4, &w1) || !word(s, ns, g + 8, &w2)) return false;
    if ((w0 & 0xFFFF0000u) != 0x3C600000u || (w1 & 0xFFFF0000u) != 0x38630000u || w2 != 0x4E800020u) return false;
    *obj = ((w0 & 0xFFFFu) << 16) + (u32)sext16(w1);
    return true;
}

// The fighter-kind switch: `cmplwi r4, nkinds-1; bgt; lis r0, hi; slwi r4, r4, 2; addic r0, r0, lo; add r0, r4, r0;
// mtctr r0; bctr`, whose every entry leads to a getter (the first such switch).
static bool find_switch(const Sect *s, u32 ns, s32 nkinds, u32 *jt_out)
{
    for (u32 i = 0; i < ns; i++) {
        if (s[i].addr >= 0x10000000u) continue;   // code only
        for (u32 p = 0; p + 32 <= s[i].size; p += 4) {
            const u8 *q = s[i].b + p;
            if (be32(q) != (0x28040000u | (u32)(nkinds - 1))) continue;
            if (be32(q + 12) != 0x5484103Au || be32(q + 20) != 0x7C040214u || be32(q + 24) != 0x7C0903A6u || be32(q + 28) != 0x4E800420u) continue;
            const u32 lis = be32(q + 8), addic = be32(q + 16);
            if ((lis & 0xFFFF0000u) != 0x3C000000u || (addic & 0xFFFF0000u) != 0x30000000u) continue;
            const u32 jt = ((lis & 0xFFFFu) << 16) + (u32)sext16(addic);
            bool ok = true;
            for (s32 k = 0; k < nkinds && ok; k++) {
                u32 obj, desc, tbl, cnt;
                ok = kind_object(s, ns, jt, k, &obj) && word(s, ns, obj + 4, &desc) && word(s, ns, desc, &tbl) && word(s, ns, desc + 4, &cnt) &&
                     cnt > 0 && cnt < 0x10000u;
            }
            if (ok) { *jt_out = jt; return true; }
        }
    }
    return false;
}

static void load(struct Sm4shDisc *d, bool update, s32 nkinds)
{
    u64 n = 0;
    u8 *f = sm4sh_disc_tread_all(d, update ? SM4SH_TITLE_UPDATE : SM4SH_TITLE_GAME, "code/cross_f.rpx", &n);
    if (!f) return;
    Sect sec[64];
    const u32 ns = load_sections(f, n, sec, 64);
    free(f);
    u32 jt;
    if (ns && nkinds <= MAX_KINDS && find_switch(sec, ns, nkinds, &jt)) {
        for (s32 k = 0; k < nkinds; k++) {
            u32 obj, desc, tbl, cnt, v;
            if (!kind_object(sec, ns, jt, k, &obj) || !word(sec, ns, obj + 4, &desc) || !word(sec, ns, desc, &tbl) || !word(sec, ns, desc + 4, &cnt))
                continue;
            u16 *fl = malloc(cnt * sizeof *fl);
            if (!fl) continue;
            bool ok = true;
            for (u32 i = 0; i < cnt && ok; i++) {
                ok = word(sec, ns, tbl + 8u * i + 4u, &v);
                fl[i] = (u16)(v & 0xFFFFu);
            }
            if (!ok) { free(fl); continue; }
            s_exe.flags[k] = fl;
            s_exe.count[k] = cnt;
        }
    }
    for (u32 i = 0; i < ns; i++) free(sec[i].b);
}

const u16 *sm4sh_exe_motion_flags(struct Sm4shDisc *d, bool update, s32 nkinds, s32 kind, u32 count)
{
    if (!d) return NULL;
    if (!s_exe.tried || s_exe.disc != d || s_exe.update != update || s_exe.nkinds != nkinds) {
        sm4sh_exe_release();
        s_exe.disc = d, s_exe.update = update, s_exe.nkinds = nkinds, s_exe.tried = true;
        load(d, update, nkinds);
    }
    if (kind < 0 || kind >= nkinds || kind >= MAX_KINDS || !s_exe.flags[kind] || s_exe.count[kind] != count) return NULL;
    return s_exe.flags[kind];
}

void sm4sh_exe_release(void)
{
    for (int k = 0; k < MAX_KINDS; k++) free(s_exe.flags[k]);
    memset(&s_exe, 0, sizeof s_exe);
}
