// brawl_modfs.c — see brawl_modfs.h. A small read-only FAT32 reader for a Brawl mod's
// Dolphin SD-card image (superfloppy or MBR, VFAT long names, case-insensitive), exposing
// the pack's PF tree (the folder holding fighter/) as the mod's overlay root.
#include "brawl_modfs.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_assets.h"
#include "sm_lock.h"
#include "sm_path.h"

#if defined(_WIN32)
#define MF_SEEK(f, off) _fseeki64((f), (__int64)(off), SEEK_SET)
#else
#define MF_SEEK(f, off) fseeko((f), (off_t)(off), SEEK_SET)
#endif

#define MOD_MAX_DIRS 512
#define MOD_MAX_NAME 255

typedef struct ModEnt {
    char name[MOD_MAX_NAME + 1];
    u32 cluster;
    u32 size;
    bool dir;
} ModEnt;

typedef struct ModDir {
    u32 cluster;
    ModEnt *e;
    u32 n, cap;
} ModDir;

struct BrawlModFs {
    FILE *f;
    u32 bps, spc, cluster_size;
    u32 root_cluster;
    u32 fat_entries;
    u64 fat_off, data_off;
    u32 *fat;
    u32 pf_cluster;
    char pack_dir[MOD_MAX_NAME + 1];
    ModDir dirs[MOD_MAX_DIRS];
    u32 ndirs;
    char path[520];
};

static u32 le16(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8; }
static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

static bool seek_read(BrawlModFs *m, u64 off, void *buf, size_t n)
{
    if (MF_SEEK(m->f, off) != 0) return false;
    return fread(buf, 1, n, m->f) == n;
}

static bool parse_boot(const u8 *b, u32 *bps, u32 *spc, u32 *res, u32 *nfats, u32 *fatsz, u32 *rootclus, u32 *total)
{
    const u32 bp = le16(b + 11), sp = b[13], rs = le16(b + 14), nf = b[16];
    const u32 f16 = le16(b + 22), f32 = le32(b + 36), tot = le32(b + 32), rc = le32(b + 44);
    if (bp != 512) return false;
    if (sp == 0 || (sp & (sp - 1)) || sp > 128) return false;
    if (rs == 0 || nf == 0 || nf > 4) return false;
    if (f16 != 0 || f32 == 0 || tot == 0) return false;
    if (rc < 2) return false;
    *bps = bp;
    *spc = sp;
    *res = rs;
    *nfats = nf;
    *fatsz = f32;
    *rootclus = rc;
    *total = tot;
    return true;
}

BrawlModFs *brawl_modfs_open(const char *path, char *err, size_t errlen)
{
    if (err && errlen) err[0] = 0;
    FILE *f = fopen(path, "rb");
    if (!f) {
        if (err && errlen) snprintf(err, errlen, "%s: cannot open", path);
        return NULL;
    }
    u8 sec[512];
    if (fread(sec, 1, sizeof sec, f) != sizeof sec) {
        if (err && errlen) snprintf(err, errlen, "%s: too short", path);
        fclose(f);
        return NULL;
    }
    u32 bps, spc, res, nfats, fatsz, rootclus, total;
    u64 part = 0;
    bool ok = parse_boot(sec, &bps, &spc, &res, &nfats, &fatsz, &rootclus, &total);
    if (!ok) {
        // MBR: pick the first partition entry whose boot sector is FAT32.
        for (int i = 0; i < 4 && !ok; i++) {
            const u8 *pe = sec + 0x1BE + 16 * i;
            if (pe[4] == 0) continue;
            u64 lba = le32(pe + 8);
            if (!lba) continue;
            u8 bs[512];
            if (MF_SEEK(f, lba * 512) != 0 || fread(bs, 1, sizeof bs, f) != sizeof bs) continue;
            if (parse_boot(bs, &bps, &spc, &res, &nfats, &fatsz, &rootclus, &total)) {
                part = lba * 512;
                ok = true;
            }
        }
    }
    if (!ok) {
        if (err && errlen) snprintf(err, errlen, "%s: not a FAT32 image", path);
        fclose(f);
        return NULL;
    }
    BrawlModFs *m = calloc(1, sizeof *m);
    if (!m) {
        fclose(f);
        return NULL;
    }
    m->f = f;
    m->bps = bps;
    m->spc = spc;
    m->cluster_size = spc * bps;
    m->root_cluster = rootclus;
    m->fat_off = part + (u64)res * bps;
    m->data_off = part + (u64)(res + nfats * fatsz) * bps;
    m->fat_entries = (u32)(((u64)fatsz * bps) / 4);
    snprintf(m->path, sizeof m->path, "%s", path);
    // Keep the first FAT in memory: lookups walk chains often (costume scans).
    const u64 fat_bytes = (u64)fatsz * bps;
    if (fat_bytes > (64u << 20)) {   // absurd for an SD image
        brawl_modfs_close(m);
        if (err && errlen) snprintf(err, errlen, "%s: FAT too large", path);
        return NULL;
    }
    m->fat = malloc(fat_bytes ? (size_t)fat_bytes : 4);
    if (!m->fat || !seek_read(m, m->fat_off, m->fat, (size_t)fat_bytes)) {
        brawl_modfs_close(m);
        if (err && errlen) snprintf(err, errlen, "%s: cannot read FAT", path);
        return NULL;
    }

    // Find the pack's PF folder (the one holding a "fighter" directory).
    ModDir *root = NULL;
    // (use a temporary lookup path; dir_get is defined below)
    extern ModDir *brawl_modfs_dir_get_(BrawlModFs *, u32);
    root = brawl_modfs_dir_get_(m, rootclus);
    if (root) {
        for (u32 i = 0; i < root->n && !m->pf_cluster; i++) {
            if (!root->e[i].dir || root->e[i].cluster < 2) continue;
            ModDir *d1 = brawl_modfs_dir_get_(m, root->e[i].cluster);
            if (!d1) continue;
            for (u32 j = 0; j < d1->n && !m->pf_cluster; j++) {
                if (d1 && d1->e[j].dir && !strcasecmp(d1->e[j].name, "pf")) {
                    u32 pc = d1->e[j].cluster;
                    if (pc < 2) continue;
                    ModDir *pd = brawl_modfs_dir_get_(m, pc);
                    if (!pd) continue;
                    for (u32 k = 0; k < pd->n; k++)
                        if (pd->e[k].dir && !strcasecmp(pd->e[k].name, "fighter")) {
                            m->pf_cluster = pc;
                            snprintf(m->pack_dir, sizeof m->pack_dir, "%s", root->e[i].name);
                            break;
                        }
                }
            }
        }
        // Also accept a PF directory directly at the root.
        if (!m->pf_cluster) {
            for (u32 j = 0; j < root->n && !m->pf_cluster; j++) {
                if (root->e[j].dir && !strcasecmp(root->e[j].name, "pf") && root->e[j].cluster >= 2) {
                    u32 pc = root->e[j].cluster;
                    ModDir *pd = brawl_modfs_dir_get_(m, pc);
                    if (!pd) continue;
                    for (u32 k = 0; k < pd->n; k++)
                        if (pd->e[k].dir && !strcasecmp(pd->e[k].name, "fighter")) {
                            m->pf_cluster = pc;
                            m->pack_dir[0] = 0;
                            break;
                        }
                }
            }
        }
    }
    if (!m->pf_cluster) {
        brawl_modfs_close(m);
        if (err && errlen) snprintf(err, errlen, "%s: no pf/fighter tree", path);
        return NULL;
    }
    return m;
}

void brawl_modfs_close(BrawlModFs *m)
{
    if (!m) return;
    if (m->f) fclose(m->f);
    for (u32 i = 0; i < m->ndirs; i++) free(m->dirs[i].e);
    free(m->fat);
    free(m);
}

BrawlModFs *brawl_modfs_open_default(void)
{
    char path[520];
    const char *env = getenv("SM_BRAWL_MOD_SD");
    if (env) {
        if (!env[0] || !strcmp(env, "0")) return NULL;
        snprintf(path, sizeof path, "%s", env);
    } else {
        snprintf(path, sizeof path, "%s/mods/project_rex/user/Wii/sd.raw", sm_data_dir());
    }
    char err[160];
    return brawl_modfs_open(path, err, sizeof err);
}

const char *brawl_modfs_path(const BrawlModFs *m) { return m ? m->path : NULL; }

static u32 fat_next(BrawlModFs *m, u32 c)
{
    if (c < 2 || c >= m->fat_entries) return 0;
    u32 v = m->fat[c] & 0x0FFFFFFFu;
    if (v < 2 || v >= 0x0FFFFFF8u) return 0;
    return v;
}

static void utf16_to_utf8(const u16 *u, int n, char *out, size_t cap)
{
    size_t o = 0;
    for (int i = 0; i < n; i++) {
        u32 c = u[i];
        if (c == 0 || c == 0xFFFF) break;
        if (c < 0x80) {
            if (o + 1 < cap) out[o++] = (char)c;
        } else if (c < 0x800) {
            if (o + 2 < cap) {
                out[o++] = (char)(0xC0 | (c >> 6));
                out[o++] = (char)(0x80 | (c & 0x3F));
            }
        } else {
            if (o + 3 < cap) {
                out[o++] = (char)(0xE0 | (c >> 12));
                out[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
                out[o++] = (char)(0x80 | (c & 0x3F));
            }
        }
    }
    out[o] = 0;
}

static void dir_add(ModDir *d, const ModEnt *e)
{
    if (d->n == d->cap) {
        u32 nc = d->cap ? d->cap * 2 : 32;
        ModEnt *ne = realloc(d->e, (size_t)nc * sizeof *ne);
        if (!ne) return;
        d->e = ne;
        d->cap = nc;
    }
    d->e[d->n++] = *e;
}

static ModDir *dir_parse(BrawlModFs *m, u32 cluster)
{
    if (cluster < 2) return NULL;
    u32 bytes = 0, cap = 0;
    u8 *buf = NULL;
    u32 c = cluster, guard = 0;
    while (c >= 2 && guard++ < 200000) {
        if (bytes + m->cluster_size > cap) {
            u32 nc = cap ? cap * 2 : m->cluster_size * 4;
            while (nc < bytes + m->cluster_size) nc *= 2;
            u8 *nb = realloc(buf, nc);
            if (!nb) {
                free(buf);
                return NULL;
            }
            buf = nb;
            cap = nc;
        }
        if (!seek_read(m, m->data_off + (u64)(c - 2) * m->cluster_size, buf + bytes, m->cluster_size)) {
            free(buf);
            return NULL;
        }
        bytes += m->cluster_size;
        c = fat_next(m, c);
    }
    if (!buf) return NULL;

    if (m->ndirs >= MOD_MAX_DIRS) {
        free(buf);
        return NULL;
    }
    ModDir *d = &m->dirs[m->ndirs++];
    memset(d, 0, sizeof *d);
    d->cluster = cluster;

    u16 lfn[20][13];
    bool lfn_have[20];
    memset(lfn_have, 0, sizeof lfn_have);
    int lfn_max = 0;

    for (u32 off = 0; off + 32 <= bytes; off += 32) {
        const u8 *e = buf + off;
        if (e[0] == 0) break;
        if (e[0] == 0xE5) {
            memset(lfn_have, 0, sizeof lfn_have);
            lfn_max = 0;
            continue;
        }
        const u8 attr = e[11];
        if (attr == 0x0F) {
            int seq = e[0] & 0x1F;
            if (seq >= 1 && seq <= 20) {
                u16 *chunk = lfn[seq - 1];
                for (int i = 0; i < 5; i++) chunk[i] = (u16)(e[1 + 2 * i] | e[2 + 2 * i] << 8);
                for (int i = 0; i < 6; i++) chunk[5 + i] = (u16)(e[14 + 2 * i] | e[15 + 2 * i] << 8);
                for (int i = 0; i < 2; i++) chunk[11 + i] = (u16)(e[28 + 2 * i] | e[29 + 2 * i] << 8);
                lfn_have[seq - 1] = true;
                if (seq > lfn_max) lfn_max = seq;
            } else {
                memset(lfn_have, 0, sizeof lfn_have);
                lfn_max = 0;
            }
            continue;
        }
        if (attr & 0x08) {   // volume label
            memset(lfn_have, 0, sizeof lfn_have);
            lfn_max = 0;
            continue;
        }
        ModEnt me;
        memset(&me, 0, sizeof me);
        bool have_lfn = lfn_max > 0 && lfn_have[0];
        if (have_lfn) {
            u16 units[260];
            int nu = 0;
            for (int s = 0; s < lfn_max && s < 20 && nu < 260; s++) {
                if (!lfn_have[s]) break;
                for (int k = 0; k < 13 && nu < 260; k++) units[nu++] = lfn[s][k];
            }
            utf16_to_utf8(units, nu, me.name, sizeof me.name);
        } else {
            {
                int k = 0;
                for (int i = 0; i < 8; i++) {
                    u8 ch = e[i];
                    if (ch == ' ') break;
                    if (i == 0 && ch == 0x05) ch = 0xE5;
                    if ((e[12] & 0x08) && ch >= 'A' && ch <= 'Z') ch = (u8)(ch + 32);
                    if (k < MOD_MAX_NAME) me.name[k++] = (char)ch;
                }
                char ext[4];
                int ek = 0;
                for (int i = 8; i < 11; i++) {
                    u8 ch = e[i];
                    if (ch == ' ') break;
                    if ((e[12] & 0x10) && ch >= 'A' && ch <= 'Z') ch = (u8)(ch + 32);
                    if (ek < 3) ext[ek++] = (char)ch;
                }
                if (ek && k < MOD_MAX_NAME) {
                    me.name[k++] = '.';
                    for (int i = 0; i < ek && k < MOD_MAX_NAME; i++) me.name[k++] = ext[i];
                }
                me.name[k] = 0;
            }
        }
        memset(lfn_have, 0, sizeof lfn_have);
        lfn_max = 0;
        if (!me.name[0] || !strcmp(me.name, ".") || !strcmp(me.name, "..")) continue;
        me.cluster = (u32)le16(e + 20) << 16 | le16(e + 26);
        me.size = le32(e + 28);
        me.dir = (attr & 0x10) != 0;
        dir_add(d, &me);
    }
    free(buf);
    return d;
}

// (extern-declared in brawl_modfs_open so the pack-tree probe can use the directory cache)
ModDir *brawl_modfs_dir_get_(BrawlModFs *m, u32 cluster)
{
    for (u32 i = 0; i < m->ndirs; i++)
        if (m->dirs[i].cluster == cluster) return &m->dirs[i];
    return dir_parse(m, cluster);
}

static bool find_child(BrawlModFs *m, u32 dcluster, const char *name, ModEnt *out)
{
    ModDir *d = brawl_modfs_dir_get_(m, dcluster);
    if (!d) return false;
    for (u32 i = 0; i < d->n; i++)
        if (!strcasecmp(d->e[i].name, name)) {
            if (out) *out = d->e[i];
            return true;
        }
    return false;
}

static bool resolve_from_locked(BrawlModFs *m, u32 start, const char *path, ModEnt *out)
{
    memset(out, 0, sizeof *out);
    if (!m || start < 2) return false;
    const char *p = path;
    while (*p == '/') p++;
    out->dir = true;
    out->cluster = start;
    if (!*p) return true;
    u32 cur = start;
    while (*p) {
        const char *s = strchr(p, '/');
        size_t len = s ? (size_t)(s - p) : strlen(p);
        if (len == 0) {
            p = s ? s + 1 : p + len;
            continue;
        }
        if (len > MOD_MAX_NAME) return false;
        char comp[MOD_MAX_NAME + 1];
        memcpy(comp, p, len);
        comp[len] = 0;
        ModEnt e;
        if (!find_child(m, cur, comp, &e)) return false;
        const char *next = s ? s + 1 : NULL;
        while (next && *next == '/') next++;
        if (!next || !*next) {
            *out = e;
            return true;
        }
        if (!e.dir || e.cluster < 2) return false;
        cur = e.cluster;
        p = next;
    }
    // path ended with '/': the last directory itself
    return false;
}

static bool resolve_locked(BrawlModFs *m, const char *path, ModEnt *out)
{
    return resolve_from_locked(m, m ? m->pf_cluster : 0, path, out);
}

s64 brawl_modfs_file_size(BrawlModFs *m, const char *path)
{
    if (!m || !path) return -1;
    sm_lock(SM_GAME_BRAWL);
    ModEnt e;
    bool ok = resolve_locked(m, path, &e);
    sm_unlock(SM_GAME_BRAWL);
    if (!ok || e.dir) return -1;
    return (s64)e.size;
}

u32 brawl_modfs_list(BrawlModFs *m, const char *dir, BrawlModEntry *out, u32 max, u32 *total)
{
    if (total) *total = 0;
    if (!m) return 0;
    sm_lock(SM_GAME_BRAWL);
    ModEnt e;
    const bool ok = resolve_locked(m, dir ? dir : "", &e);
    ModDir *d = ok && e.dir ? brawl_modfs_dir_get_(m, e.cluster) : NULL;
    const u32 n = d ? d->n : 0;
    u32 k = 0;
    for (u32 i = 0; i < n && out && k < max; i++) {
        snprintf(out[k].name, sizeof out[k].name, "%s", d->e[i].name);
        out[k].dir = d->e[i].dir;
        k++;
    }
    if (total) *total = n;
    sm_unlock(SM_GAME_BRAWL);
    return k;
}

static u8 *read_from(BrawlModFs *m, u32 start, const char *path, u32 *size)
{
    if (!m || !path) return NULL;
    sm_lock(SM_GAME_BRAWL);
    ModEnt e;
    if (!resolve_from_locked(m, start, path, &e) || e.dir) {
        sm_unlock(SM_GAME_BRAWL);
        return NULL;
    }
    const u32 n = e.size;
    u8 *b = malloc(n ? n : 1);
    if (!b) {
        sm_unlock(SM_GAME_BRAWL);
        return NULL;
    }
    u32 done = 0, c = e.cluster, guard = 0;
    while (done < n) {
        if (c < 2 || guard++ > 200000) {
            free(b);
            sm_unlock(SM_GAME_BRAWL);
            return NULL;
        }
        u32 take = n - done < m->cluster_size ? n - done : m->cluster_size;
        if (!seek_read(m, m->data_off + (u64)(c - 2) * m->cluster_size, b + done, take)) {
            free(b);
            sm_unlock(SM_GAME_BRAWL);
            return NULL;
        }
        done += take;
        if (done < n) {
            c = fat_next(m, c);
            if (!c) {
                free(b);
                sm_unlock(SM_GAME_BRAWL);
                return NULL;
            }
        }
    }
    sm_unlock(SM_GAME_BRAWL);
    if (size) *size = n;
    return b;
}

u8 *brawl_modfs_read(BrawlModFs *m, const char *path, u32 *size)
{
    return read_from(m, m ? m->pf_cluster : 0, path, size);
}

u8 *brawl_modfs_read_root(BrawlModFs *m, const char *path, u32 *size)
{
    return read_from(m, m ? m->root_cluster : 0, path, size);
}

const char *brawl_modfs_pack_dir(const BrawlModFs *m)
{
    return m ? m->pack_dir : "";
}
