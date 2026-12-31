// ulteffecttool — lists Smash Ultimate's effect packages (ult_eff.h) from the user's data.arc.
//
//   ulteffecttool [--arc data.arc] [--cache DIR] PKG list [FILTER]       the handles (name, hash40, flags, emitter set)
//   ulteffecttool PKG set NAME|HASH|N [-v]                             one handle's emitter set, emitters and textures
//   ulteffecttool PKG textures                                          the texture ids and names
//   ulteffecttool PKG png DIR [NAME|HASH|N]                             decode (a set's / all) textures to DIR/<name>.png
//   ulteffecttool PKG scan                                              every emitter's decoded fields, one line each
//   ulteffecttool PKG dump NAME|N EMITTER                               the emitter record's non-zero words
//   ulteffecttool PKG verts MODELID                                     one primitive model's vertices (position, uv, colour)
//   ulteffecttool PKG g3pr FILE                                         the primitive models' bytes
//   ulteffecttool PKG opaque                                            the mesh emitters sampling a map with no alpha of its own
//   ulteffecttool PKG raw                                               every emitter's whole record as hex words (tools/ult_effrec.py reads it)
//   ulteffecttool PKG secs NAME|N                                       a set's EMTR section headers, the bytes before each record and its children (none: a section is a header and the record)
// PKG: "common" (effect/system/common/ef_common.eff), a fighter folder name (effect/fighter/<n>/ef_<n>.eff), or an archive path.
// The package, its textures and models are read at run time and never kept in the repo; --png writes outside it.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rm_png.h"
#include "sm_cache.h"
#include "ult_draw_rules.h"
#include "ult_eff.h"
#include "ult_fs.h"
#include "ult_hash.h"

static u32 ult_eff_rd32_at(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

static f32 f_of(u32 v)
{
    f32 f;
    memcpy(&f, &v, 4);
    return f;
}

static s32 pick_handle(const UltEff *e, const char *a)
{
    char *end;
    if (!strncmp(a, "0x", 2)) return ult_eff_find(e, strtoull(a, NULL, 16));
    long n = strtol(a, &end, 10);
    if (!*end && n >= 0 && n < (long)e->nh) return (s32)n;
    char lo[96];
    size_t k = 0;
    for (; a[k] && k < 95; k++) lo[k] = (char)((a[k] >= 'A' && a[k] <= 'Z') ? a[k] + 32 : a[k]);
    lo[k] = 0;
    return ult_eff_find(e, ult_hash40(lo));
}

static void print_emitter(UltEff *e, const UltEffEmitter *m, bool verbose)
{
    printf("    %-22s life %-4d (+%u%%)", m->name, (int)ult_eff_rd32(m, 0x8B8), ult_eff_rd32(m, 0x8BC));
    for (u32 k = 0; k < 3; k++) {
        s32 t = ult_eff_emitter_tex(e, m, k);
        if (t >= 0) printf(" tex%u=%s", k, e->tex[t].name);
        else if (ult_eff_rd32(m, 0x9F0 + 0x20 * k) != 0xFFFFFFFFu) printf(" tex%u=?%08x", k, ult_eff_rd32(m, 0x9F0 + 0x20 * k));
    }
    printf("\n");
    if (verbose) {
        printf("      color0 keys %u alpha0 %u color1 %u alpha1 %u scale %u\n", ult_eff_rd32(m, 0x60), ult_eff_rd32(m, 0x64),
               ult_eff_rd32(m, 0x68), ult_eff_rd32(m, 0x6C), ult_eff_rd32(m, 0x70));
        const u32 mid = ult_eff_rd32(m, 0x8C8);   // (a mesh emitter: its G3PR model)
        if (mid != 0xFFFFFFFFu) {
            const UltEffMesh *me = ult_eff_mesh(e, mid);
            printf("      mesh 0x%08x %s (%u verts, %u tris)\n", mid, me ? me->name : "(missing)", me ? me->nv : 0, me ? me->ni / 3 : 0);
        }
    }
}

static void dump_words(const UltEffEmitter *m)
{
    for (u32 o = 0; o < ULT_EFF_REC; o += 16) {
        u32 w[4];
        bool any = false;
        for (int i = 0; i < 4; i++) w[i] = ult_eff_rd32(m, o + 4 * i), any |= w[i] != 0;
        if (!any) continue;
        printf("%04x:", o);
        for (int i = 0; i < 4; i++) {
            u32 v = w[i];
            f32 f = f_of(v);
            if (!v) printf("          .");
            else if ((v >= 0x30000000u && v <= 0x50000000u) || (v >= 0xB0000000u && v <= 0xD0000000u)) printf(" %10.4g", (double)f);
            else if (v >= 0x80000000u) printf(" %10d", (int)v);
            else if (v < 100000) printf(" %10u", v);
            else printf("   0x%07x", v);
        }
        printf("\n");
    }
}

int main(int argc, char **argv)
{
    const char *arc = getenv("ULT_ARC"), *cache = NULL;
    int i = 1;
    for (; i < argc && !strncmp(argv[i], "--", 2); i++) {
        if (!strcmp(argv[i], "--arc") && i + 1 < argc) arc = argv[++i];
        else if (!strcmp(argv[i], "--cache") && i + 1 < argc) cache = argv[++i];
    }
    if (argc - i < 2) {
        fputs("usage: ulteffecttool [--arc data.arc] [--cache DIR] PKG list|set|textures|png|scan|dump ...\n", stderr);
        return 2;
    }
    const char *pkg = argv[i], *cmd = argv[i + 1];
    char path[256];
    if (!strcmp(pkg, "common")) snprintf(path, sizeof path, "effect/system/common/ef_common.eff");
    else if (strchr(pkg, '/')) snprintf(path, sizeof path, "%s", pkg);
    else snprintf(path, sizeof path, "effect/fighter/%s/ef_%s.eff", pkg, pkg);
    if (!cache) cache = sm_cache_default_dir(0, "ultimate/arc");
    char err[256] = "";
    UltFs *fs = ult_fs_open(arc, cache, err, sizeof err);
    if (!fs) {
        fprintf(stderr, "ulteffecttool: %s\n", err);
        return 1;
    }
    u32 size = 0;
    u8 *buf = ult_fs_read(fs, path, &size);
    if (!buf) {
        fprintf(stderr, "ulteffecttool: %s: not found\n", path);
        return 1;
    }
    UltEff *e = ult_eff_parse(buf, size, err, sizeof err);
    if (!e) {
        fprintf(stderr, "ulteffecttool: %s: %s\n", path, err);
        free(buf);
        return 1;
    }
    const char *a0 = i + 2 < argc ? argv[i + 2] : NULL, *a1 = i + 3 < argc ? argv[i + 3] : NULL;
    if (!strcmp(cmd, "list")) {
        printf("%s: %u handles, %u emitter sets, %u emitters, %u textures\n", path, e->nh, e->nset, e->nem, e->ntex);
        for (u32 k = 0; k < e->nh; k++) {
            const UltEffHandle *h = &e->h[k];
            if (a0 && !strstr(h->name, a0)) continue;
            printf("%4u %-34s 0x%010llx flags %08x  set %-4d %s\n", k, h->name, (unsigned long long)h->hash, h->flags, (int)h->set,
                   h->set >= 0 ? e->set[h->set].name : "-");
        }
    } else if (!strcmp(cmd, "models")) {   // the handles with an effect model (claim ult.eff.handle-model): "handle model set|- group"
        for (u32 k = 0; k < e->nh; k++) {
            const UltEffHandle *h = &e->h[k];
            if (h->model < 0) continue;
            printf("%s %s %s %s %u\n", h->name, e->mname[h->model], h->set >= 0 ? e->set[h->set].name : "-", h->grp_count ? "group" : "-", h->grp_count);
        }
    } else if (!strcmp(cmd, "set") && a0) {
        s32 hi = pick_handle(e, a0);
        if (hi < 0) {
            fprintf(stderr, "no such handle %s\n", a0);
            return 1;
        }
        const UltEffHandle *h = &e->h[hi];
        printf("%s (0x%010llx flags %08x): ", h->name, (unsigned long long)h->hash, h->flags);
        if (h->set < 0) {
            printf("no emitter set (group %u+%u)\n", h->grp_start, h->grp_count);
        } else {
            const UltEffSet *s = &e->set[h->set];
            printf("set %s, %u emitters\n", s->name, s->count);
            bool v = a1 && !strcmp(a1, "-v");
            for (u32 k = 0; k < s->count; k++) print_emitter(e, &e->em[s->first + k], v);
        }
    } else if (!strcmp(cmd, "textures")) {
        for (u32 k = 0; k < e->ntex; k++) printf("%4u 0x%08llx %-40s bntx %d\n", k, (unsigned long long)e->tex[k].id, e->tex[k].name, (int)e->tex[k].index);
    } else if (!strcmp(cmd, "png") && a0) {
        char out[512];
        u32 n = 0, bad = 0;
        bool *want = calloc(e->ntex ? e->ntex : 1, 1);
        if (a1) {
            s32 hi = pick_handle(e, a1);
            if (hi >= 0 && e->h[hi].set >= 0) {
                const UltEffSet *s = &e->set[e->h[hi].set];
                for (u32 k = 0; k < s->count; k++)
                    for (u32 q = 0; q < 3; q++) {
                        s32 t = ult_eff_emitter_tex(e, &e->em[s->first + k], q);
                        if (t >= 0) want[t] = true;
                    }
            }
        } else {
            memset(want, 1, e->ntex);
        }
        for (u32 k = 0; k < e->ntex; k++) {
            if (!want[k]) continue;
            RmImage im;
            if (!ult_eff_tex_decode(e, k, &im, err, sizeof err)) {
                fprintf(stderr, "%s: %s\n", e->tex[k].name, err);
                bad++;
                continue;
            }
            snprintf(out, sizeof out, "%s/%s.png", a0, e->tex[k].name);
            rm_write_png(out, im.rgba, im.w, im.h);
            free(im.rgba);
            n++;
        }
        printf("wrote %u textures (%u failed)\n", n, bad);
        free(want);
    } else if (!strcmp(cmd, "scan")) {
        for (u32 k = 0; k < e->nem; k++) {
            const UltEffEmitter *m = &e->em[k];
            printf("%-28s %-20s life %4d face %u model %08x\n", e->set[m->set].name, m->name, (int)ult_eff_rd32(m, 0x8B8), m->d[0x8AA], ult_eff_rd32(m, 0x8C8));   // (facing kind 0x8AA, the primitive model's hash 0x8C8: -1 a sprite)
        }
    } else if (!strcmp(cmd, "g3pr") && a0) {   // the primitive-model section's bytes to a file (offline analysis; the file is game data: keep it out of the repo)
        FILE *f = e->g3pr ? fopen(a0, "wb") : NULL;
        if (!f) return 1;
        fwrite(e->buf + e->g3pr_sec, 1, e->g3pr_size + (u32)(e->g3pr - e->buf) - e->g3pr_sec, f);
        fclose(f);
        printf("g3pr: %u bytes at package offset 0x%x\n", e->g3pr_size, (unsigned)(e->g3pr - e->buf));
    } else if (!strcmp(cmd, "startrot")) {   // mesh emitters with a start angle: whether the kind / 0x754 rule turns the model, and "particle" where its particles take it on an axis the record does not let turn (claim ult.vfx.mesh-particle-start-angle)
        for (u32 k = 0; k < e->nem; k++) {
            const UltEffEmitter *m = &e->em[k];
            if (ult_eff_rd32(m, 0x8C8) == 0xFFFFFFFFu) continue;
            f32 a[3];
            for (int c = 0; c < 3; c++) { const u32 w = ult_eff_rd32(m, 0x700 + 4u * (u32)c); memcpy(&a[c], &w, 4); }
            if (a[0] == 0.0F && a[1] == 0.0F && a[2] == 0.0F) continue;
            const bool old = ult_vfx_mesh_start_angles(m->d);
            bool chg = false;
            for (int c = 0; c < 3; c++)
                if (a[c] != 0.0F && old && !m->d[0x8B0 + c]) chg = true;
            printf("%-28s %-22s kind %2u 754 %08x flags %u%u%u start %.3f %.3f %.3f old %d%s\n", e->set[m->set].name, m->name, ult_eff_rd32(m, 0x8C4), ult_eff_rd32(m, 0x754),
                   m->d[0x8B0], m->d[0x8B1], m->d[0x8B2], (double)a[0], (double)a[1], (double)a[2], (int)old, chg ? "  particle" : "");
        }
    } else if (!strcmp(cmd, "meshes")) {   // the primitive models and the emitters that name them
        (void)ult_eff_mesh(e, 0);
        for (u32 k = 0; k < e->nmesh; k++) {
            const UltEffMesh *m = &e->mesh[k];
            f32 lo[3] = { 1e30F, 1e30F, 1e30F }, hi[3] = { -1e30F, -1e30F, -1e30F };
            for (u32 i = 0; i < m->nv; i++)
                for (int q = 0; q < 3; q++) lo[q] = m->pos[i][q] < lo[q] ? m->pos[i][q] : lo[q], hi[q] = m->pos[i][q] > hi[q] ? m->pos[i][q] : hi[q];
            printf("model %08x %-40s %5u verts %5u idx  bbox %.2f %.2f %.2f .. %.2f %.2f %.2f\n", m->id, m->name, m->nv, m->ni, (double)lo[0], (double)lo[1], (double)lo[2], (double)hi[0], (double)hi[1], (double)hi[2]);
        }
        for (u32 k = 0; k < e->nem; k++) {
            const UltEffEmitter *m = &e->em[k];
            u32 id = ult_eff_rd32(m, 0x8C8);
            if (id == 0xFFFFFFFFu) continue;
            const UltEffMesh *mm = ult_eff_mesh(e, id);
            printf("  %-26s %-22s model %08x %s kind %u\n", e->set[m->set].name, m->name, id, mm ? mm->name : "(none)", ult_eff_rd32(m, 0x8C4));
        }
    } else if (!strcmp(cmd, "opaque")) {   // the mesh emitters (drawn by the effect shader, tex_raw) whose sampler textures have no alpha of their own (claim ult.vfx.raw-opaque-red-alpha)
        u8 *op = calloc(e->ntex ? e->ntex : 1, 1);   // 0 unknown, 1 opaque, 2 not, 3 no decode
        u32 nm = 0, no = 0;
        for (u32 k = 0; op && k < e->nem; k++) {
            const UltEffEmitter *m = &e->em[k];
            if (ult_eff_rd32(m, 0x8C8) == 0xFFFFFFFFu) continue;
            nm++;
            bool any = false;
            for (u32 s = 0; s < 3; s++) {
                s32 t = ult_eff_emitter_tex(e, m, s);
                if (t < 0) continue;
                if (!op[t]) {
                    RmImage im;
                    char er[128];
                    op[t] = 3;
                    if (ult_eff_tex_decode(e, (u32)t, &im, er, sizeof er)) {
                        op[t] = ult_vfx_tex_alpha_from_red(im.rgba, (size_t)im.w * im.h) ? 1 : 2;
                        free(im.rgba);
                    }
                }
                if (op[t] == 1) printf("  %-26s %-22s sampler %u %s\n", e->set[m->set].name, m->name, s, e->tex[t].name), any = true;
            }
            no += any;
        }
        printf("opaque: %u of %u mesh emitters sample a map with no alpha of its own\n", no, nm);
        free(op);
    } else if (!strcmp(cmd, "chroma")) {   // every emitter whose sampler 0 is a map with no alpha of its own and colour in it: its mean chroma, the colour combine 0x8F8, the blend 0x89E (claim ult.vfx.opaque-picture)
        for (u32 k = 0; k < e->nem; k++) {
            const UltEffEmitter *m = &e->em[k];
            s32 t = ult_eff_emitter_tex(e, m, 0);
            RmImage im;
            char er[128];
            if (t < 0 || !ult_eff_tex_decode(e, (u32)t, &im, er, sizeof er)) continue;
            const size_t n = (size_t)im.w * im.h;
            if (ult_vfx_tex_alpha_from_red(im.rgba, n)) {
                double c = 0.0;
                for (size_t i = 0; i < n; i++) {
                    const u8 *q = im.rgba + i * 4;
                    const u8 hi = q[0] > q[1] ? (q[0] > q[2] ? q[0] : q[2]) : (q[1] > q[2] ? q[1] : q[2]), lo = q[0] < q[1] ? (q[0] < q[2] ? q[0] : q[2]) : (q[1] < q[2] ? q[1] : q[2]);
                    c += (double)(hi - lo) / 255.0;
                }
                printf("  %-28s %-22s %-32s chroma %.3f picture %d 8f8 %u 89e %u 903 %u mesh %d\n", e->set[m->set].name, m->name, e->tex[t].name, c / (double)n,
                       (int)ult_vfx_tex_picture(im.rgba, n), m->d[0x8F8], m->d[0x89E], m->d[0x903], ult_eff_rd32(m, 0x8C8) != 0xFFFFFFFFu);
            }
            free(im.rgba);
        }
    } else if (!strcmp(cmd, "verts") && a0) {   // one primitive model's vertices (position, uv, colour) by its id (the record's 0x8C8, hex), for offline checks
        const UltEffMesh *m = ult_eff_mesh(e, (u32)strtoul(a0, NULL, 16));
        if (!m) return 1;
        for (u32 i = 0; i < m->nv; i++)
            printf("%g %g %g  %g %g  %u %u %u %u\n", (double)m->pos[i][0], (double)m->pos[i][1], (double)m->pos[i][2], (double)m->uv[i][0], (double)m->uv[i][1],
                   m->col ? m->col[i][0] : 255, m->col ? m->col[i][1] : 255, m->col ? m->col[i][2] : 255, m->col ? m->col[i][3] : 255);
    } else if (!strcmp(cmd, "raw")) {   // every emitter's whole record as hex words (offline analysis): "set emitter w0 w1 ..."
        for (u32 k = 0; k < e->nem; k++) {
            const UltEffEmitter *m = &e->em[k];
            printf("%s %s", e->set[m->set].name, m->name);
            for (u32 o = 0; o < ULT_EFF_REC; o += 4) printf(" %x", ult_eff_rd32(m, o));
            printf("\n");
        }
    } else if (!strcmp(cmd, "kids")) {   // every emitter whose section has children (header word +8): "set emitter SIG size name w0 w1 ..." per child (offline survey)
        for (u32 k = 0; k < e->nem; k++) {
            const UltEffEmitter *m = &e->em[k];
            const u8 *h = e->buf + m->sec;
            const u32 ch = ult_eff_rd32_at(h + 8);
            if (ch == 0xFFFFFFFFu || !ch) continue;
            u64 c = (u64)m->sec + ch;
            for (int g = 0; g < 64 && c + 0x20 <= e->size; g++) {
                const u8 *q = e->buf + c;
                const u32 bin = ult_eff_rd32_at(q + 0x14), sz = ult_eff_rd32_at(q + 4), nx = ult_eff_rd32_at(q + 12);
                printf("%s %s %.4s %x", e->set[m->set].name, m->name, (const char *)q, sz);
                if (!memcmp(q, "EMTR", 4) && c + bin + ULT_EFF_REC <= e->size) {
                    printf(" %.64s", (const char *)q + bin + 0x10);
                    for (u32 o = 0; o < ULT_EFF_REC; o += 4) printf(" %x", ult_eff_rd32_at(q + bin + o));
                }
                printf("\n");
                if (nx == 0xFFFFFFFFu || !nx) break;
                c += nx;
            }
        }
    } else if (!strcmp(cmd, "attrs")) {   // every emitter's attribute sections (the emitter animations EAxx ...): "set emitter SIG size words..." (offline survey)
        for (u32 k = 0; k < e->nem; k++) {
            const UltEffEmitter *m = &e->em[k];
            const u8 *h = e->buf + m->sec;
            for (u64 at = ult_eff_rd32_at(h + 0x10) != 0xFFFFFFFFu ? m->sec + ult_eff_rd32_at(h + 0x10) : 0; at && at + 0x20 <= e->size;) {
                const u8 *q = e->buf + at;
                const u32 bin = ult_eff_rd32_at(q + 0x14), sz = ult_eff_rd32_at(q + 4), nx = ult_eff_rd32_at(q + 12);
                printf("%s %s %.4s %x", e->set[m->set].name, m->name, (const char *)q, sz);
                for (u32 o = 0; o + bin < sz && o < 0x140 && at + bin + o + 4 <= e->size; o += 4) printf(" %08x", ult_eff_rd32_at(q + bin + o));
                printf("\n");
                if (nx == 0xFFFFFFFFu || !nx) break;
                at += nx;
            }
        }
    } else if (!strcmp(cmd, "secs") && a0) {   // the section headers of a set's emitters and their children (the animation tracks): offsets, signatures, sizes
        s32 hi = pick_handle(e, a0);
        if (hi < 0 || e->h[hi].set < 0) return 1;
        const UltEffSet *s = &e->set[e->h[hi].set];
        for (u32 k = 0; k < s->count; k++) {
            const UltEffEmitter *m = &e->em[s->first + k];
            const u8 *h = e->buf + m->sec;
            printf("%s / %s at 0x%x record at +0x%x:", s->name, m->name, m->sec, (unsigned)(m->d - e->buf) - m->sec);
            for (u32 o = 0; o < 0x20; o += 4) printf(" %x", ult_eff_rd32_at(h + o));
            printf("\n");
            for (u32 o = 0x20; o < (u32)(m->d - e->buf) - m->sec; o += 16) {   // the bytes between the header and the record
                printf("   +%02x:", o);
                for (u32 q = 0; q < 16; q += 4) printf(" %08x", ult_eff_rd32_at(h + o + q));
                printf("\n");
            }
            // the attribute sections after the record (header word +0x10: the emitter's animation tracks "EAxx", custom fields ...): signature, header and words
            for (u64 at = ult_eff_rd32_at(h + 0x10) != 0xFFFFFFFFu ? m->sec + ult_eff_rd32_at(h + 0x10) : 0; at && at + 0x20 <= e->size;) {
                const u8 *q = e->buf + at;
                const u32 bin = ult_eff_rd32_at(q + 0x14), sz = ult_eff_rd32_at(q + 4), nx = ult_eff_rd32_at(q + 12);
                printf("   attr at +0x%llx %.4s:", (unsigned long long)(at - m->sec), (const char *)q);
                for (u32 o = 4; o < 0x20; o += 4) printf(" %x", ult_eff_rd32_at(q + o));
                printf("\n     ");
                for (u32 o = 0; o < sz && o < 0x100 && at + bin + o + 4 <= e->size; o += 4) printf(" %08x", ult_eff_rd32_at(q + bin + o));
                printf("\n");
                if (nx == 0xFFFFFFFFu || !nx) break;
                at += nx;
            }
            u32 ch = ult_eff_rd32_at(h + 8);
            u64 c = m->sec;
            if (ch != 0xFFFFFFFFu && ch) {
                c += ch;
                for (int g = 0; g < 16 && c + 0x20 <= e->size; g++) {
                    const u8 *q = e->buf + c;
                    printf("   child at +0x%llx %.4s:", (unsigned long long)(c - m->sec), (const char *)q);
                    for (u32 o = 4; o < 0x20; o += 4) printf(" %x", ult_eff_rd32_at(q + o));
                    printf("\n");
                    u32 nx = ult_eff_rd32_at(q + 12);
                    if (nx == 0xFFFFFFFFu || !nx) break;
                    c += nx;
                }
            }
        }
    } else if (!strcmp(cmd, "dump") && a0 && a1) {
        s32 hi = pick_handle(e, a0);
        if (hi < 0 || e->h[hi].set < 0) return 1;
        const UltEffSet *s = &e->set[e->h[hi].set];
        for (u32 k = 0; k < s->count; k++) {
            const UltEffEmitter *m = &e->em[s->first + k];
            if (!strcmp(m->name, a1) || (atoi(a1) == (int)k && a1[0] >= '0' && a1[0] <= '9')) {
                printf("%s / %s\n", s->name, m->name);
                {   // (the attribute sections it carries: emitter animations and fields)
                    static const char kEa[ULT_EA_N][5] = { "EAC0", "EAC1", "EAA0", "EAA1", "EAET", "EAER", "EAES", "EATR", "EAPL", "EASL", "EAOV", "EADV", "EASS",
                                                           "FSPN", "FMAG", "FCOV", "FPAD", "FRN1", "FCLN", "FRND", "FCOL" };
                    printf("sections:");
                    for (u32 q = 0; q < ULT_EA_N; q++)
                        if (m->ea[q]) printf(" %s", kEa[q]);
                    printf("\n");
                }
                dump_words(m);
            }
        }
    } else {
        fputs("unknown command\n", stderr);
        return 2;
    }
    ult_eff_free(e);
    ult_fs_close(fs);
    return 0;
}
