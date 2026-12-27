// brawl_audio_rsar.c — Brawl's sound data formats (see brawl_audio_rsar.h). Presentation code: every
// read is bounds-checked, a bad offset reads as 0 / fails the lookup.
#include "brawl_audio_rsar.h"

#include <stdlib.h>
#include <string.h>

#include "au_dsp.h"
#include "sm_data.h"

// --- bounded reads ----------------------------------------------------------------------------------

static u32 rd32(const u8 *b, u32 size, u32 o) { return (u64)o + 4 <= size ? be_u32(b + o) : 0; }
static u16 rd16(const u8 *b, u32 size, u32 o) { return (u64)o + 2 <= size ? be_u16(b + o) : 0; }
static u8 rd8(const u8 *b, u32 size, u32 o) { return o < size ? b[o] : 0; }
static f32 rdf(const u8 *b, u32 size, u32 o) { return (u64)o + 4 <= size ? be_f32(b + o) : 0.0F; }

// A DataRef at `o` resolved against `base`: 0 when it is null or out of the buffer.
static u32 dref(const u8 *b, u32 size, u32 base, u32 o)
{
    u32 v = rd32(b, size, o + 4);
    if (!v || (u64)base + v >= size) return 0;
    return base + v;
}

// --- RSAR --------------------------------------------------------------------------------------------

u32 brsar_meta_size(const u8 *head, u32 size)
{
    if (size < 0x28 || memcmp(head, "RSAR", 4)) return 0;
    return be_u32(head + 0x20);
}

bool brsar_parse(Brsar *r, u8 *meta, u32 size)
{
    memset(r, 0, sizeof *r);
    r->meta = meta;
    r->size = size;
    if (size < 0x28 || memcmp(meta, "RSAR", 4) || (be_u16(meta + 6) >> 8) != 1) return false;
    u32 symb = be_u32(meta + 0x10), info = be_u32(meta + 0x18);
    r->file_image = be_u32(meta + 0x20);
    if (!symb || !info || (u64)symb + 8 > size || (u64)info + 0x30 > size) return false;
    if (memcmp(meta + symb, "SYMB", 4) || memcmp(meta + info, "INFO", 4)) return false;
    r->symb = symb + 8;
    r->info = info + 8;
    r->sounds = dref(meta, size, r->info, r->info);
    r->players = dref(meta, size, r->info, r->info + 16);
    r->files = dref(meta, size, r->info, r->info + 24);
    r->groups = dref(meta, size, r->info, r->info + 32);
    r->nsounds = rd32(meta, size, r->sounds);
    r->nplayers = rd32(meta, size, r->players);
    r->nfiles = rd32(meta, size, r->files);
    r->ngroups = rd32(meta, size, r->groups);
    return r->sounds && r->nsounds;
}

void brsar_free(Brsar *r)
{
    free(r->meta);
    memset(r, 0, sizeof *r);
}

static u32 item(const Brsar *r, u32 table, u32 n, u32 i)
{
    return i < n ? dref(r->meta, r->size, r->info, table + 4 + 8 * i) : 0;
}

const char *brsar_string(const Brsar *r, u32 id)
{
    u32 tab = r->symb + rd32(r->meta, r->size, r->symb);
    if (id >= rd32(r->meta, r->size, tab)) return NULL;
    u32 o = r->symb + rd32(r->meta, r->size, tab + 4 + 4 * id);
    if (o >= r->size || !memchr(r->meta + o, 0, r->size - o)) return NULL;
    return (const char *)r->meta + o;
}

bool brsar_sound(const Brsar *r, u32 id, BrsarSound *out)
{
    u32 s = item(r, r->sounds, r->nsounds, id);
    if (!s) return false;
    const u8 *m = r->meta;
    memset(out, 0, sizeof *out);
    out->name = brsar_string(r, rd32(m, r->size, s));
    out->file = rd32(m, r->size, s + 4);
    out->player = rd32(m, r->size, s + 8);
    u32 p3 = dref(m, r->size, r->info, s + 0xC);
    out->flags3d = p3 ? rd32(m, r->size, p3) : 0xFFFFFFFFu;
    out->volume = rd8(m, r->size, s + 0x14);
    out->player_prio = rd8(m, r->size, s + 0x15);
    out->type = rd8(m, r->size, s + 0x16);
    u32 d = dref(m, r->size, r->info, s + 0x18);
    out->wsd = -1;
    if (out->type == BRSAR_WAVE && d) {
        out->wsd = (s32)rd32(m, r->size, d);
        out->chan_prio = rd8(m, r->size, d + 8);
    }
    return true;
}

s32 brsar_find_sound(const Brsar *r, const char *name)
{
    for (u32 i = 0; i < r->nsounds; i++) {
        u32 s = item(r, r->sounds, r->nsounds, i);
        const char *n = s ? brsar_string(r, rd32(r->meta, r->size, s)) : NULL;
        if (n && !strcmp(n, name)) return (s32)i;
    }
    return -1;
}

static bool eq(const char *a, const char *b, bool ignore_case)
{
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (ignore_case) {
            if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
            if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        }
        if (x != y) return false;
    }
    return !*a && !*b;
}

s32 brsar_find_group(const Brsar *r, const char *name, bool ignore_case)
{
    for (u32 g = 0; g < r->ngroups; g++) {
        u32 gi = item(r, r->groups, r->ngroups, g);
        const char *n = gi ? brsar_string(r, rd32(r->meta, r->size, gi)) : NULL;
        if (n && eq(n, name, ignore_case)) return (s32)g;
    }
    return -1;
}

u32 brsar_player_max(const Brsar *r, u32 player)
{
    u32 p = item(r, r->players, r->nplayers, player);
    return p ? rd8(r->meta, r->size, p + 4) : 0;
}

bool brsar_file_pos(const Brsar *r, u32 file, u32 k, u32 *group, u32 *index)
{
    u32 f = item(r, r->files, r->nfiles, file);
    u32 t = f ? dref(r->meta, r->size, r->info, f + 0x14) : 0;
    u32 p = t ? item(r, t, rd32(r->meta, r->size, t), k) : 0;
    if (!p) return false;
    *group = rd32(r->meta, r->size, p);
    *index = rd32(r->meta, r->size, p + 4);
    return true;
}

const char *brsar_file_path(const Brsar *r, u32 file)
{
    u32 f = item(r, r->files, r->nfiles, file);
    u32 p = f ? dref(r->meta, r->size, r->info, f + 0xC) : 0;
    if (!p || !memchr(r->meta + p, 0, r->size - p)) return NULL;
    return (const char *)r->meta + p;
}

bool brsar_group(const Brsar *r, u32 g, u32 *off, u32 *size, u32 *woff, u32 *wsize, u32 *nitems)
{
    u32 gi = item(r, r->groups, r->ngroups, g);
    if (!gi) return false;
    const u8 *m = r->meta;
    *off = rd32(m, r->size, gi + 0x10);
    *size = rd32(m, r->size, gi + 0x14);
    *woff = rd32(m, r->size, gi + 0x18);
    *wsize = rd32(m, r->size, gi + 0x1C);
    u32 it = dref(m, r->size, r->info, gi + 0x20);
    *nitems = it ? rd32(m, r->size, it) : 0;
    return true;
}

bool brsar_group_item(const Brsar *r, u32 g, u32 i, u32 *file, u32 *off, u32 *size, u32 *woff, u32 *wsize)
{
    u32 gi = item(r, r->groups, r->ngroups, g);
    u32 it = gi ? dref(r->meta, r->size, r->info, gi + 0x20) : 0;
    u32 p = it ? item(r, it, rd32(r->meta, r->size, it), i) : 0;
    if (!p) return false;
    const u8 *m = r->meta;
    *file = rd32(m, r->size, p);
    *off = rd32(m, r->size, p + 4);
    *size = rd32(m, r->size, p + 8);
    *woff = rd32(m, r->size, p + 0xC);
    *wsize = rd32(m, r->size, p + 0x10);
    return true;
}

// --- RWSD and its waves --------------------------------------------------------------------------------

// A DSP address's sample (ogws AxVoice::GetSampleByDspAddress with no base): ADPCM nibbles (14 samples
// per 16 nibbles), PCM16 samples, PCM8 bytes.
static u32 addr_sample(u32 fmt, u32 a) { return fmt == 2 ? au_dsp_sample_index(a) : a; }

static bool decode_channel(const u8 *wi, u32 wisize, u32 fmt, u32 loop_end, const u8 *data, u32 dsize, s16 *out, u32 n)
{
    (void)wisize;
    if (fmt == 2) {
        AuDspState st;
        memset(&st, 0, sizeof st);
        for (int k = 0; k < 16; k++) st.coef[k] = (s16)be_u16(wi + 2 * k);
        st.ps = (u8)be_u16(wi + 0x22);
        st.hist1 = (s16)be_u16(wi + 0x24);
        st.hist2 = (s16)be_u16(wi + 0x26);
        u32 got = au_dsp_decode(data, dsize, 2, loop_end, &st, out, n);
        for (u32 i = got; i < n; i++) out[i] = 0;
        return got > 0;
    }
    for (u32 i = 0; i < n; i++) {
        if (fmt == 1) out[i] = (u64)2 * i + 2 <= dsize ? (s16)be_u16(data + 2 * i) : 0;
        else out[i] = i < dsize ? (s16)((s8)data[i] * 256) : 0;
    }
    return true;
}

bool brsar_rwsd_decode(const u8 *rwsd, u32 size, const u8 *wave, u32 wsize, s32 index, BrsarWave *out)
{
    memset(out, 0, sizeof *out);
    if (size < 0x20 || memcmp(rwsd, "RWSD", 4) || index < 0) return false;
    u32 data = rd32(rwsd, size, 0x10), wblk = rd32(rwsd, size, 0x18);
    if (!data || !wblk || data >= size || wblk >= size) return false;
    u32 base = data + 8;
    if ((u32)index >= rd32(rwsd, size, base)) return false;
    u32 wsd = dref(rwsd, size, base, base + 4 + 8 * (u32)index);
    u32 info = wsd ? dref(rwsd, size, base, wsd) : 0;
    u32 notes = wsd ? dref(rwsd, size, base, wsd + 16) : 0;
    u32 note = notes && rd32(rwsd, size, notes) ? dref(rwsd, size, base, notes + 4) : 0;
    if (!info || !note) return false;
    out->pitch = rdf(rwsd, size, info);
    out->pan = rd8(rwsd, size, info + 4);
    for (u32 k = 0; k < 3; k++) out->fx_send[k] = rd8(rwsd, size, info + 6 + k);
    out->main_send = rd8(rwsd, size, info + 9);
    s32 wi_index = (s32)rd32(rwsd, size, note);
    out->attack = rd8(rwsd, size, note + 4);
    out->decay = rd8(rwsd, size, note + 5);
    out->sustain = rd8(rwsd, size, note + 6);
    out->release = rd8(rwsd, size, note + 7);
    out->note_volume = rd8(rwsd, size, note + 0xD);
    out->note_pan = rd8(rwsd, size, note + 0xE);
    f32 np = rdf(rwsd, size, note + 0x10);
    out->pitch *= np > 0.0F ? np : 1.0F;
    if (!(out->pitch > 0.0F)) out->pitch = 1.0F;
    if (wi_index < 0 || (u32)wi_index >= rd32(rwsd, size, wblk + 8)) return false;
    u32 wi = wblk + rd32(rwsd, size, wblk + 12 + 4 * (u32)wi_index);
    if ((u64)wi + 0x1C > size) return false;
    u32 fmt = rwsd[wi], loop = rwsd[wi + 1], nch = rwsd[wi + 2];
    u32 rate = ((u32)rwsd[wi + 3] << 16) + be_u16(rwsd + wi + 4);
    u32 lstart = be_u32(rwsd + wi + 8), lend = be_u32(rwsd + wi + 12);
    u32 chtab = wi + be_u32(rwsd + wi + 16), doff = be_u32(rwsd + wi + 20);
    if (fmt > 2 || nch < 1 || nch > 2 || !rate) return false;
    // ADPCM from nibble 2 (the first frame's first sample) to the end address; PCM up to it
    u32 n = fmt == 2 ? au_dsp_samples_between(2, lend) : lend + 1;
    if (!n || n > (1u << 24)) return false;
    s16 *ch[2] = { NULL, NULL };
    bool ok = true;
    for (u32 c = 0; c < nch && ok; c++) {
        u32 ci = wi + rd32(rwsd, size, chtab + 4 * c);
        u32 coff = rd32(rwsd, size, ci), aoff = rd32(rwsd, size, ci + 4);
        u64 at = (u64)doff + coff;
        if (at >= wsize || (fmt == 2 && ((u64)wi + aoff + 0x28 > size))) {
            ok = false;
            break;
        }
        ch[c] = malloc(sizeof(s16) * n);
        ok = decode_channel(rwsd + wi + aoff, size - wi - aoff, fmt, lend, wave + at, wsize - (u32)at, ch[c], n);
    }
    if (!ok) {
        free(ch[0]);
        free(ch[1]);
        return false;
    }
    if (nch == 2) {
        out->pcm = malloc(sizeof(s16) * 2 * n);
        for (u32 i = 0; i < n; i++) out->pcm[2 * i] = ch[0][i], out->pcm[2 * i + 1] = ch[1][i];
        free(ch[0]);
        free(ch[1]);
    } else {
        out->pcm = ch[0];
    }
    out->frames = n;
    out->rate = rate;
    out->channels = (u8)nch;
    out->loop = loop ? 1 : 0;
    u32 ls = addr_sample(fmt, lstart) - addr_sample(fmt, fmt == 2 ? 2 : 0);
    out->loop_start = out->loop && ls < n ? ls : 0;
    return true;
}

u32 brsar_release_frames(u8 release)
{
    // ogws EnvGenerator::CalcRelease: 0.1 dB per ms; the voice is heard down to about -60 dB
    if (release >= 127) return 0;
    f32 rate = release == 126 ? 24.0F : release < 50 ? (f32)(release * 2 + 1) / 128.0F / 5.0F : 60.0F / (f32)(126 - release) / 5.0F;
    f32 ms = 600.0F / rate;
    if (ms > 4000.0F) ms = 4000.0F;
    return (u32)(ms * (f32)AU_RATE / 1000.0F);
}

// --- RSTM ----------------------------------------------------------------------------------------------

bool brstm_open(BrstmStream *s, const u8 *f, u32 size)
{
    memset(s, 0, sizeof *s);
    if (size < 0x40 || memcmp(f, "RSTM", 4)) return false;
    u32 head = rd32(f, size, 0x10), adpc = rd32(f, size, 0x18);
    if (!head || head + 0x20 > size) return false;
    u32 base = head + 8;
    u32 di = dref(f, size, base, head + 8), ct = dref(f, size, base, head + 0x18);
    if (!di || !ct || (u64)di + 0x34 > size) return false;
    u32 fmt = f[di], nch = f[di + 2];
    if (fmt != 2 || nch < 1) return false;   // Brawl's streams are all DSP ADPCM
    s->f = f;
    s->size = size;
    s->loop = f[di + 1];
    s->channels = nch;
    s->rate = ((u32)f[di + 3] << 16) + be_u16(f + di + 4);
    s->block_header = be_u16(f + di + 6);
    s->loop_start = be_u32(f + di + 8);
    s->end = be_u32(f + di + 0xC);
    s->data = be_u32(f + di + 0x10);
    s->nblocks = be_u32(f + di + 0x14);
    s->block_size = be_u32(f + di + 0x18);
    s->block_samples = be_u32(f + di + 0x1C);
    s->last_size = be_u32(f + di + 0x20);
    s->last_samples = be_u32(f + di + 0x24);
    s->last_padded = be_u32(f + di + 0x28);
    s->adpc = adpc ? adpc + 8 : 0;
    if (!s->rate || !s->nblocks || !s->block_samples || !s->block_size || s->block_samples > (1u << 20)) return false;
    for (u32 c = 0; c < 2; c++) {
        u32 ch = dref(f, size, base, ct + 4 + 8 * (c < nch ? c : 0));
        u32 ai = ch ? dref(f, size, base, ch) : 0;
        if (!ai || (u64)ai + 0x28 > size) return false;
        for (int k = 0; k < 16; k++) s->coef[c][k] = (s16)be_u16(f + ai + 2 * k);
    }
    s->buf = malloc(sizeof(s16) * 2 * s->block_samples);
    s->mono = malloc(sizeof(s16) * s->block_samples);
    return s->buf && s->mono;
}

void brstm_close(BrstmStream *s)
{
    free(s->buf);
    free(s->mono);
    memset(s, 0, sizeof *s);
}

static bool brstm_block(BrstmStream *s, u32 b)
{
    if (b >= s->nblocks) return false;
    bool last = b + 1 == s->nblocks;
    u32 n = last ? s->last_samples : s->block_samples, stride = last ? s->last_padded : s->block_size;
    u64 at = (u64)s->data + (u64)b * (s->block_header + (u64)s->block_size * s->channels) + s->block_header;
    for (u32 c = 0; c < 2; c++) {
        u32 cc = c < s->channels ? c : 0;
        u64 o = at + (u64)cc * stride;
        if (o >= s->size) return false;
        AuDspState st;
        memset(&st, 0, sizeof st);
        memcpy(st.coef, s->coef[c], sizeof st.coef);
        if (s->adpc) {
            u32 h = s->adpc + (b * s->channels + cc) * 4;
            st.hist1 = (s16)rd16(s->f, s->size, h);
            st.hist2 = (s16)rd16(s->f, s->size, h + 2);
        }
        u32 avail = s->size - (u32)o;
        u32 bytes = stride < avail ? stride : avail;
        u32 got = au_dsp_decode_frames(s->f + o, bytes, n, &st, s->mono);
        for (u32 i = 0; i < n; i++) s->buf[2 * i + c] = i < got ? s->mono[i] : 0;
    }
    s->buf_frames = n;
    s->block = b;
    s->pos = b * s->block_samples;
    s->at = 0;
    return true;
}

u32 brstm_read(void *user, s16 *out, u32 frames)
{
    BrstmStream *s = user;
    u32 done = 0;
    for (u32 guard = 0; done < frames && guard < 64; guard++) {
        if (!s->buf_frames || s->at >= s->buf_frames) {
            u32 next = s->buf_frames ? s->block + 1 : 0;
            u32 skip = 0;
            if (s->buf_frames && (next >= s->nblocks || s->pos + s->buf_frames >= s->end)) {
                if (!s->loop) return done;   // the song ends
                next = s->loop_start / s->block_samples;
                skip = s->loop_start % s->block_samples;
            }
            if (!brstm_block(s, next)) return done;
            s->at = skip;
            if (s->pos + s->buf_frames > s->end && s->end > s->pos) s->buf_frames = s->end - s->pos;
            if (s->at >= s->buf_frames) return done;
        }
        u32 k = s->buf_frames - s->at;
        if (k > frames - done) k = frames - done;
        memcpy(out + 2 * done, s->buf + 2 * s->at, sizeof(s16) * 2 * k);
        s->at += k;
        done += k;
    }
    return done;
}

// --- snd_bgm.dat ---------------------------------------------------------------------------------------

s32 brawl_bgm_list_main(const u8 *dat, u32 size, u32 list)
{
    for (u32 o = 0x20; (u64)o + 12 <= size; o += 12) {
        u32 l = dat[o];
        if (l == 0xFF) break;
        if (l == list) return (s32)be_u32(dat + o + 4);
    }
    return -1;
}
