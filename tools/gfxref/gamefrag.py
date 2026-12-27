"""Ultimate's fighter fragment programs as formulas (research/ultimate/graphics.md, PB-GFX-MARIO; claims ult.shader.fighter-pbs, ult.shader.fighter-skin).
Transcribed by hand from the dumped programs (the decompiled GLSL: 0139f32c... the metal / roughness workflow every non-skin fighter material uses,
5f7f39fe... the skin variant) and checked against the draw log's constant buffers (tools/gfxref/fightermats.py). numpy, per pixel, linear light, before the post
(the tone map and the colour grade). All vectors are world space, shape (..., 3); scalars (...). "L" is the direction TOWARD the light
(= -c11[56..58]); the constants are the fragment constant buffers' words: c11 = the scene (key colour c11[52..54], rim colour c11[40..42] and its
amount c11[43], the fighter's own L1 spherical-harmonics set c11[76..87] as (x, y, z, constant) per channel), c10 (the rim's direction c10[48..50] and
the reflection cube's gain c10[205] x c10[196..198]), c9 (the material: CV13 colour [0..2], CV14 [4..6], CV8.x [7], CF8 [16]).
"""
import numpy as np

LUMA = np.array([0.2126, 0.7152, 0.0722])


def _dot(a, b):
    return (a * b).sum(-1)


def _norm(a):
    return a / np.maximum(np.linalg.norm(a, axis=-1, keepdims=True), 1e-9)


def srgb_to_lin(c):
    c = np.asarray(c, float)
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def sh_eval(sh, n):
    """sh: (3, 4) rows (x, y, z, constant) per colour channel; n (..., 3) -> (..., 3), the vertex shader's ambient at the vertex normal"""
    return np.stack([(n * sh[c, :3]).sum(-1) + sh[c, 3] for c in range(3)], -1)


def fighter_pbs(N, Ng, V, A, M, R, AO, S, NORa, P4, cube, C, skin=None, off=()):
    """The fragment program's colour (before the fog multiply, which is 1 on these fighters).
    N the shading normal (normal map applied), Ng the vertex normal, V toward the eye, A the albedo x CV13 (linear), M / R / AO / S = PRM r / g / b / a,
    NORa the normal map's alpha, P4 the shadow term (variance shadow, ^4), cube (..., 3) the reflection cube at the reflection vector (lod from R), C the constants
    (dict: key (3), L (3), sh (3, 4), rim (3), rim_w, rim_dir (3), cv14 (3), cf8, cv8x, cubegain (3), sflag: PRM.a drives F0 else 0.1699).
    skin: None, or dict(cv30x, cv30y, cv11 (3), vnl): the skin variant (PRM.r is the scattering mask, there is no metal)."""
    L, key = np.asarray(C['L'], float), np.asarray(C['key'], float)
    nl = np.clip(_dot(N, L), 0, 1) * 0.3183
    nv = np.clip(_dot(N, V), 0, 1)
    eamb = np.maximum(sh_eval(C['sh'], Ng), 1e-4)                      # in_attr6 / in_attr7 (the vertex's set at its normal)
    s = S if C.get('sflag', True) else 0.1699
    r = np.maximum(R, 0.01)
    alpha = r * r
    if skin is None:
        D = A * (1 - M)[..., None]
        F0 = (M[..., None] * (A - 0.2 * s[..., None])) + 0.2 * s[..., None]
    else:
        msss = M * skin['cv30x']
        cv11 = np.asarray(skin['cv11'], float)
        D = A * (1 - msss)[..., None]
        F0 = np.broadcast_to((0.2 * s)[..., None], A.shape)
    # the diffuse: the key light (shadowed) and the ambient (occluded)
    direct = (nl * P4)[..., None] * key
    diff = D * (direct + AO[..., None] * eamb)
    if skin is not None:   # the scattering: the ambient and a wrapped key light through the scattering colour (no N.L, no albedo)
        wrap = np.clip(skin['vnl'] * skin['cv30y'] * 0.5 + 0.5, 0, 1)
        diff = diff + (msss[..., None] * cv11) * (AO[..., None] * eamb + (P4 * wrap * 0.3183)[..., None] * key)
    # the reflection: F with the geometric occlusion (1 + 1.3 Ng.R)^2 x the normal map's alpha
    Rv = 2 * nv[..., None] * N - V
    occ = NORa * np.clip(1.3 * _dot(Ng, Rv) + 1, 0, 1) ** 2
    f5 = np.clip(1 - nv, 0, 1) ** 5
    F = (F0 + (np.maximum(F0, (1 - r)[..., None]) - F0) * f5[..., None]) * occ[..., None]
    gain = np.asarray(C['cubegain'], float)
    col = diff if 'cube' in off else diff * (1 - F) + F * (AO[..., None] * cube * gain)
    # the direct specular: GGX x Schlick-Smith with the game's N.L/pi in it, x AO, x the occlusion, x a second 1/pi
    H = _norm(V + L)
    nh = np.clip(_dot(N, H), 0, 1)
    k = alpha / 2
    dd = (nh * nh * (alpha * alpha - 1) + 1) ** 2
    Dg = alpha * alpha / np.maximum(dd, 1e-9)
    G = 1.0 / np.maximum((k + nv * (1 - k)) * (k + nl * (1 - k)), 1e-9)
    vh = np.clip(_dot(H, L), 0, 1)
    Fh = F0 + (1 - F0) * ((1 - vh) ** 5)[..., None]
    spec = (nl * Dg * G)[..., None] * Fh * (P4[..., None] * key) * (AO * occ)[..., None] * 0.31831
    if 'spec' not in off:
        col = col + spec
    # the rim: toward the ambient's colour tinted by the albedo (CF8), renormalised to the ambient's luma x CV14, x the scene's rim colour
    amax = np.maximum(A.max(-1, keepdims=True), 0.004)
    tint = eamb * np.clip(1 - C['cf8'] * (1 - A / amax), 0, 1)
    lt = np.maximum((tint * LUMA).sum(-1, keepdims=True), 1e-6)
    rimc = tint * (np.asarray(C['cv14']) * (eamb * LUMA).sum(-1, keepdims=True) / lt) * np.asarray(C['rim'])
    rd = np.asarray(C['rim_dir'], float)
    amt = C['cv8x'] * (AO * occ) * np.clip(_dot(N, rd) + 1, 0, 1) * np.clip(N[..., 1] + 1, 0, 1) * np.clip(1 - nv, 0, 1) ** 4 * C['rim_w']
    return col if 'rim' in off else col + amt[..., None] * (rimc - col)
