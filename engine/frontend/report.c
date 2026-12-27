// report.c — see report.h.
#include "report.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "desyncdump.h"
#include "ss_base.h"

#ifdef SM_REPORT_ZLIB
#include <zlib.h>
#endif

static u64 file_size(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 ? (u64)st.st_size : 0;
}

static void add(ReportPlan *p, const char *path, const char *folder)
{
    if (p->n == REPORT_MAX_ITEMS) return;
    ReportItem *it = &p->item[p->n];
    const char *base = path;
    for (const char *c = path; *c; c++)
        if (*c == '/' || *c == '\\') base = c + 1;
    snprintf(it->path, sizeof it->path, "%s", path);
    snprintf(it->name, sizeof it->name, "%s/%s", folder, base);
    it->size = file_size(path);
    p->total += it->size;
    p->n++;
}

s32 report_plan(const char *dir, ReportPlan *p)
{
    memset(p, 0, sizeof *p);
    char(*l)[APPLOG_PATH_MAX] = malloc(sizeof *l * REPORT_DUMPS);
    s32 n = applog_list(dir, APPLOG_PREFIX, ".log", l, REPORT_LOGS);
    for (s32 i = 0; i < n; i++) add(p, l[i], "logs");
    n = applog_list(dir, RECORDING_PREFIX, ".smrep", l, REPORT_RECORDINGS);
    for (s32 i = 0; i < n; i++) add(p, l[i], "recordings");
    n = applog_list(dir, DESYNC_PREFIX, ".smds", l, REPORT_DUMPS);
    for (s32 i = 0; i < n; i++) {
        add(p, l[i], "desync");
        char txt[APPLOG_PATH_MAX + 8];
        snprintf(txt, sizeof txt, "%.*s.txt", (int)(strlen(l[i]) - 5), l[i]);
        if (file_size(txt)) add(p, txt, "desync");
    }
    free(l);
    return p->n;
}

s32 report_plan_imports(const char *dir, ReportPlan *p)
{
    char(*l)[APPLOG_PATH_MAX] = malloc(sizeof *l * REPORT_IMPORTS);
    s32 n = l ? applog_list(dir, "20", ".txt", l, REPORT_IMPORTS) : 0;   // (import reports' names start with the year)
    for (s32 i = 0; i < n; i++) add(p, l[i], "imports");
    free(l);
    return p->n;
}

// --- the zip ------------------------------------------------------------------------------------------

static u32 crc32_of(const u8 *p, size_t n)
{
    static u32 table[256];
    if (!table[1])
        for (u32 i = 0; i < 256; i++) {
            u32 c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    u32 c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

// Raw deflate of src into a malloc'd buffer; NULL when it doesn't help (the entry is stored).
static u8 *deflate_raw(const u8 *src, size_t n, size_t *out_n)
{
#ifdef SM_REPORT_ZLIB
    z_stream z;
    memset(&z, 0, sizeof z);
    if (deflateInit2(&z, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) return NULL;
    size_t cap = deflateBound(&z, (uLong)n);
    u8 *out = malloc(cap ? cap : 1);
    z.next_in = (Bytef *)src;
    z.avail_in = (uInt)n;
    z.next_out = out;
    z.avail_out = (uInt)cap;
    int r = deflate(&z, Z_FINISH);
    *out_n = z.total_out;
    deflateEnd(&z);
    if (r != Z_STREAM_END || *out_n >= n) {
        free(out);
        return NULL;
    }
    return out;
#else
    (void)src, (void)n, (void)out_n;
    return NULL;
#endif
}

typedef struct ZipOut {
    FILE *f;
    u64 at;
    u8 *cd;           // the central directory, built as entries go out
    size_t cdn, cdcap;
    u16 count;
    u16 dtime, ddate;
    bool ok;
} ZipOut;

static void zput(ZipOut *z, const void *p, size_t n)
{
    if (z->ok && fwrite(p, 1, n, z->f) != n) z->ok = false;
    z->at += n;
}

static void zip_entry(ZipOut *z, const char *name, const u8 *data, size_t n)
{
    size_t cn = 0;
    u8 *comp = deflate_raw(data, n, &cn);
    const u8 *body = comp ? comp : data;
    size_t bn = comp ? cn : n;
    u16 method = comp ? 8 : 0;
    u32 crc = crc32_of(data, n);
    u16 nl = (u16)strlen(name);
    u8 h[30];
    ss_w32(h, 0x04034b50u);
    ss_w16(h + 4, 20);
    ss_w16(h + 6, 0x0800);   // UTF-8 names
    ss_w16(h + 8, method);
    ss_w16(h + 10, z->dtime);
    ss_w16(h + 12, z->ddate);
    ss_w32(h + 14, crc);
    ss_w32(h + 18, (u32)bn);
    ss_w32(h + 22, (u32)n);
    ss_w16(h + 26, nl);
    ss_w16(h + 28, 0);
    u64 local = z->at;
    zput(z, h, sizeof h);
    zput(z, name, nl);
    zput(z, body, bn);
    free(comp);
    if (z->cdn + 46 + nl > z->cdcap) {
        z->cdcap = (z->cdcap + 46 + nl) * 2;
        z->cd = realloc(z->cd, z->cdcap);
    }
    u8 *c = z->cd + z->cdn;
    ss_w32(c, 0x02014b50u);
    ss_w16(c + 4, 20);
    ss_w16(c + 6, 20);
    ss_w16(c + 8, 0x0800);
    ss_w16(c + 10, method);
    ss_w16(c + 12, z->dtime);
    ss_w16(c + 14, z->ddate);
    ss_w32(c + 16, crc);
    ss_w32(c + 20, (u32)bn);
    ss_w32(c + 24, (u32)n);
    ss_w16(c + 28, nl);
    memset(c + 30, 0, 12);   // extra, comment, disk, internal and external attributes
    ss_w32(c + 42, (u32)local);
    memcpy(c + 46, name, nl);
    z->cdn += 46 + nl;
    z->count++;
}

static u8 *read_all(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = malloc(len > 0 ? (size_t)len : 1);
    *n = len > 0 && fread(b, 1, (size_t)len, f) == (size_t)len ? (size_t)len : 0;
    fclose(f);
    return b;
}

bool report_zip(const ReportPlan *p, const char *about, const char *out_path, u64 *zip_size, char *err, size_t errlen)
{
    ZipOut z;
    memset(&z, 0, sizeof z);
    z.ok = true;
    z.f = fopen(out_path, "wb");
    if (!z.f) {
        snprintf(err, errlen, "cannot write %s", out_path);
        return false;
    }
    time_t now = time(NULL);
    struct tm tm;
#ifdef _WIN32
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    z.dtime = (u16)((tm.tm_hour << 11) | (tm.tm_min << 5) | (tm.tm_sec / 2));
    z.ddate = (u16)(((tm.tm_year - 80) << 9) | ((tm.tm_mon + 1) << 5) | tm.tm_mday);
    // report.txt: what this is, then what's in it
    size_t an = strlen(about ? about : "");
    char *txt = malloc(an + 256 + (size_t)p->n * 220);
    size_t tn = (size_t)sprintf(txt, "%s%s", about ? about : "", an && about[an - 1] != '\n' ? "\n" : "");
    tn += (size_t)sprintf(txt + tn, "\nfiles:\n");
    for (s32 i = 0; i < p->n; i++) tn += (size_t)sprintf(txt + tn, "  %10llu  %s\n", (unsigned long long)p->item[i].size, p->item[i].name);
    zip_entry(&z, "report.txt", (const u8 *)txt, tn);
    free(txt);
    for (s32 i = 0; i < p->n; i++) {
        size_t n;
        u8 *b = read_all(p->item[i].path, &n);
        if (!b) continue;   // (gone since the plan: rotated by another instance)
        zip_entry(&z, p->item[i].name, b, n);
        free(b);
    }
    u8 e[22];
    ss_w32(e, 0x06054b50u);
    ss_w16(e + 4, 0);
    ss_w16(e + 6, 0);
    ss_w16(e + 8, z.count);
    ss_w16(e + 10, z.count);
    ss_w32(e + 12, (u32)z.cdn);
    ss_w32(e + 16, (u32)z.at);
    ss_w16(e + 20, 0);
    zput(&z, z.cd, z.cdn);
    zput(&z, e, sizeof e);
    free(z.cd);
    bool ok = fclose(z.f) == 0 && z.ok;
    if (!ok) {
        snprintf(err, errlen, "writing %s failed (disk full?)", out_path);
        remove(out_path);
        return false;
    }
    if (zip_size) *zip_size = z.at;
    return true;
}
