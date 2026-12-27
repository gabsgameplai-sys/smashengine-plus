// sm4sh_mta — sm4sh_mta_parse on a small synthetic MTA (no game data): a material entry animating
// NU_colorSamplerUV over two frames, a constant one, a property it doesn't keep, and a visibility track
// (sm4sh_nud.h "MTA"; claims sm4sh.fmt.mta, sm4sh.fmt.mta-material).
#include <stdio.h>
#include <string.h>

#include "sm4sh_nud.h"

static u8 buf[2048];
static u32 top = 0x200;   // the data area's next free byte

static void put32(u32 o, u32 v) { buf[o] = (u8)(v >> 24), buf[o + 1] = (u8)(v >> 16), buf[o + 2] = (u8)(v >> 8), buf[o + 3] = (u8)v; }
static void put16(u32 o, u16 v) { buf[o] = (u8)(v >> 8), buf[o + 1] = (u8)v; }
static void putf(u32 o, f32 f)
{
    u32 u;
    memcpy(&u, &f, 4);
    put32(o, u);
}
static u32 alloc(u32 n)
{
    u32 o = top;
    top += (n + 15) & ~15u;
    return o;
}
static u32 str(const char *s)
{
    u32 o = alloc((u32)strlen(s) + 1);
    memcpy(buf + o, s, strlen(s) + 1);
    return o;
}

// A property {name, 1, 4 values, frames, 1, kind, data} with frames x 4 floats from v.
static u32 prop(const char *name, u32 frames, const f32 *v)
{
    u32 p = alloc(0x18), d = alloc(16 * frames);
    put32(p, str(name)), put32(p + 4, 1), put32(p + 8, 4), put32(p + 12, frames);
    put16(p + 16, 1), put16(p + 18, frames == 1 ? 2 : 1), put32(p + 20, d);
    for (u32 i = 0; i < 4 * frames; i++) putf(d + 4 * i, v[i]);
    return p;
}

// A material entry naming its properties.
static u32 mat(const char *name, u32 hash, u32 np, const u32 *props)
{
    u32 e = alloc(0x20), t = alloc(4 * np);
    put32(e, str(name)), put32(e + 4, hash), put32(e + 8, np), put32(e + 12, t);
    put32(e + 20, alloc(16));   // an empty pattern (has pattern 0)
    put32(e + 24, str("Linked")), put32(e + 28, 0x11111111u);
    for (u32 k = 0; k < np; k++) put32(t + 4 * k, props[k]);
    return e;
}

static int fails;
#define CHECK(c)                                                       \
    do {                                                               \
        if (!(c)) printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c), fails++; \
    } while (0)

int main(void)
{
    memset(buf, 0, sizeof buf);
    memcpy(buf, "MTA4", 4);
    put32(0x04, 17), put32(0x08, 2), put32(0x0C, 0), put32(0x10, 1), put32(0x14, 60);
    // materials: the eye's UV over two frames, a constant one, one with only another property
    const f32 eye[8] = { 1, 1, -0.125F, 0.0F, 1, 1, -0.25F, 0.5F }, still[4] = { 2, 2, 0.5F, 0.25F }, other[4] = { 1, 0, 0, 1 };
    u32 p0 = prop("NU_colorSamplerUV", 2, eye), p1 = prop("NU_colorSamplerUV", 1, still), p2 = prop("NU_fresnelColor", 1, other);
    u32 pp[2] = { p2, p0 };   // the kept property after another
    // a stage's kinds: a colour gain over three frames, a normal map's scroll, and a texture pattern on the REye material
    const f32 gain[12] = { 1, 1, 1, 1, 0.5F, 0.5F, 0.5F, 0.25F, 1, 1, 1, 1 }, nrm[4] = { 1, 1, 0, -0.5F };
    u32 p3 = prop("NU_finalColorGain", 3, gain), p4 = prop("NU_normalSamplerAUV", 1, nrm);
    u32 pb[3] = { p2, p3, p4 };
    u32 m0 = mat("LEye00", 0xFD7946C5u, 2, pp), m1 = mat("REye00", 0xAE1054DDu, 1, &p1), m2 = mat("Body", 0x12345678u, 3, pb);
    u32 pkey = alloc(16), prec = alloc(16), ptab = alloc(4);
    put32(pkey, 0x20000001u), put32(pkey + 4, 0), put32(pkey + 8, 0x20000002u), put32(pkey + 12, 3);
    put32(prec, 0x20000001u), put32(prec + 4, 2), put32(prec + 8, pkey), put32(prec + 12, 5);
    put32(ptab, prec);
    buf[m1 + 16] = 1, put32(m1 + 20, ptab);
    u32 mt = alloc(12);
    put32(mt, m0), put32(mt + 4, m1), put32(mt + 8, m2);
    put32(0x18, 3), put32(0x1C, mt);
    // visibility: a mesh hidden at 0, shown from 1
    u32 ve = alloc(12), vd = alloc(12), vk = alloc(8), vt = alloc(4);
    put32(ve, str("Mario_Result_VIS_O_OBJ")), put32(ve + 4, 0), put32(ve + 8, vd);
    put32(vd, 2), put16(vd + 4, 1), put16(vd + 6, 2), put32(vd + 8, vk);
    put16(vk, 0), buf[vk + 2] = 0, put16(vk + 4, 1), buf[vk + 6] = 1;
    put32(vt, ve);
    put32(0x20, 1), put32(0x24, vt);

    Sm4shMta m;
    CHECK(sm4sh_mta_parse(buf, top, &m));
    CHECK(m.frames == 2);
    CHECK(m.nuv == 2);
    if (m.nuv == 2) {
        CHECK(m.uv[0].hash == 0xFD7946C5u && m.uv[0].nframes == 2);
        CHECK(m.uv[0].v[0][2] == -0.125F && m.uv[0].v[1][2] == -0.25F && m.uv[0].v[1][3] == 0.5F && m.uv[0].v[1][0] == 1.0F);
        CHECK(m.uv[1].hash == 0xAE1054DDu && m.uv[1].nframes == 1 && m.uv[1].v[0][0] == 2.0F && m.uv[1].v[0][3] == 0.25F);
    }
    CHECK(m.ntrack == 4);   // the colour UV of LEye and REye, the gain, the normal scroll
    if (m.ntrack == 4) {
        CHECK(m.track[0].kind == SM4SH_MTA_UV_COLOR && m.track[0].nframes == 2);
        CHECK(m.track[2].kind == SM4SH_MTA_GAIN_FINAL && m.track[2].hash == 0x12345678u && m.track[2].nframes == 3 && m.track[2].v[1][3] == 0.25F);
        CHECK(m.track[3].kind == SM4SH_MTA_UV_NORMAL && m.track[3].v[0][3] == -0.5F);
    }
    CHECK(m.npat == 1);
    if (m.npat == 1) {
        CHECK(m.pat[0].hash == 0xAE1054DDu && m.pat[0].tex0 == 0x20000001u && m.pat[0].nkeys == 2 && m.pat[0].last == 5);
        CHECK(m.pat[0].key[1].tex == 0x20000002u && m.pat[0].key[1].frame == 3);
    }
    CHECK(m.nvis == 1);
    if (m.nvis == 1) {
        CHECK(m.vis[0].last == 2);
        CHECK(!strcmp(m.vis[0].name, "Mario_Result_VIS_O_OBJ"));
        CHECK(m.vis[0].nkeys == 2 && m.vis[0].key[0].on == 0 && m.vis[0].key[1].frame == 1 && m.vis[0].key[1].on == 1);
    }
    sm4sh_mta_free(&m);

    // without the visibility track: the materials still read
    put32(0x20, 0);
    CHECK(sm4sh_mta_parse(buf, top, &m));
    CHECK(m.nuv == 2 && m.nvis == 0);
    sm4sh_mta_free(&m);
    // truncated (the tables past the end): nothing read, refused when the visibility table is cut; not an MTA: refused
    CHECK(sm4sh_mta_parse(buf, p0 + 0x18, &m));
    CHECK(m.nuv == 0);
    sm4sh_mta_free(&m);
    put32(0x20, 1);
    CHECK(!sm4sh_mta_parse(buf, p0 + 0x18, &m));
    CHECK(m.nuv == 0 && m.uv == NULL);
    buf[0] = 'X';
    CHECK(!sm4sh_mta_parse(buf, top, &m));

    if (fails) return 1;
    printf("sm4sh_mta: ok\n");
    return 0;
}
