/*
 * zc_ach_assets.c - Pure-Retail Procedural Synthesizer for ZuCompleluxe Achievements UI
 *
 * ZERO embedded images, ZERO AI pixels, ZERO Win32 dependencies.
 * Synthesizes all 12 Achievement & Trophies UI textures strictly from retail
 * Zuma Deluxe 2003 files + compact zlib-compressed SoA donor-patch recipes.
 */
#include "zc_ach_assets.h"
#include "zc_ach_recipes.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ZC_ACH_USE_TINY_INFLATE
#include "../zc_tiny_inflate.h"
#else
#include <zlib.h>
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* Target IDs matching scratch/export_ach_c99_recipes.py */
enum {
    TGT_ACH_BG        = 0,
    TGT_REW_BG        = 1,
    TGT_BTN_REW       = 2,
    TGT_BTN_CARD      = 3,
    TGT_TROPHIES      = 4,
    TGT_ICONS_40      = 5,
    TGT_REW_ICONS_40  = 6,
    TGT_CARD_TROPHIES = 7,
    TGT_FROG_SKINS    = 8
};

static const char *const k_rgb_donor_paths[ZC_ACH_RGB_DONOR_COUNT] = {
    "images/helpback.jpg",              /* 0 */
    "images/helpfront.jpg",             /* 1 */
    "images/mmscreen.jpg",              /* 2 */
    "images/advtemple1.jpg",            /* 3 */
    "images/advtemple2.jpg",            /* 4 */
    "images/advtemple3.jpg",            /* 5 */
    "images/advtemple4.jpg",            /* 6 */
    "images/advdoor1A.jpg",             /* 7 */
    "images/advdoor4A.jpg",             /* 8 */
    "images/dialogbox.jpg",             /* 9 */
    "images/GauntBackButton.jpg",       /* 10 */
    "images/GauntNextButton.jpg",       /* 11 */
    "images/GauntPlayButton.jpg",       /* 12 */
    "images/GauntMainMenuButton.jpg",   /* 13 */
    "images/advmainmenubutton.jpg",     /* 14 */
    "images/advplaybutton.jpg",         /* 15 */
    "images/MenuButton.jpg",            /* 16 */
    "images/DialogButton.jpg",          /* 17 */
    "images/mmQUITBUTTON.jpg",          /* 18 */
    "images/mmOPTIONSBUTTON.jpg",       /* 19 */
    "images/mmARCADEBUTTON.jpg",        /* 20 */
    "images/mmGAUNTLETBUTTON.jpg",      /* 21 */
    "images/GodHead.gif",               /* 22 */
    "images/COIN.gif",                  /* 23 */
    "images/baBallYellow.gif",          /* 24 */
    "images/baBallWhite.gif",           /* 25 */
    "images/baBallBlue.gif",            /* 26 */
    "images/baBallPurple.gif",          /* 27 */
    "images/baBallRed.gif",             /* 28 */
    "images/baBallGreen.gif",           /* 29 */
    "fonts/NativeAlien48.gif",          /* 30 */
    "fonts/NativeAlienExtended18.gif",  /* 31 */
    "images/SMALLFROGonPAD.gif"         /* 32 */
};

static const char *const k_alpha_donor_paths[ZC_ACH_ALPHA_DONOR_COUNT] = {
    "images/_GauntBackButton.gif",      /* 0 */
    "images/_GauntNextButton.gif",      /* 1 */
    "images/_GauntMainMenuButton.gif",  /* 2 */
    "images/_advmainmenubutton.gif",    /* 3 */
    "images/_advplaybutton.gif",        /* 4 */
    "images/_Menubutton.gif",           /* 5 */
    "images/_Dialogbutton.gif",         /* 6 */
    "images/_gauntpracticebutton.gif",  /* 7 */
    "images/_gauntsurvivalbutton.gif",  /* 8 */
    "images/_advtemple1.gif",           /* 9 */
    "images/_advtemple2.gif",           /* 10 */
    "images/_advtemple3.gif",           /* 11 */
    "images/_advtemple4.gif",           /* 12 */
    "images/_GodHead.gif",              /* 13 */
    "images/_ballalpha.gif",            /* 14 */
    "images/_COIN.gif",                 /* 15 */
    "images/_mmhat.gif",                /* 16 */
    "images/_SMALLFROGonPAD.gif",       /* 17 */
    "images/_mmQUITBUTTON.gif",         /* 18 */
    "images/_mmOPTIONSBUTTON.gif"       /* 19 */
};

typedef struct { int rgb_id; int mask_id; int cel_w; } V3BtnSpec;
static const V3BtnSpec k_v3_btn_specs[8] = {
    { 10,  0,  93 },
    { 11,  1,  94 },
    { 12, -1, 140 },
    { 13,  2, 141 },
    { 14,  3, 125 },
    { 15,  4,  97 },
    { 16,  5,  79 },
    { 17,  6, 120 }
};

/* Little-endian readers */
static uint16_t rd_u16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static uint32_t rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static float clamp_f(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}
static uint8_t clamp_u8(float v) {
    if (v <= 0.0f) return 0u;
    if (v >= 255.0f) return 255u;
    return (uint8_t)(v + 0.5f);
}
static float smoothstep_f(float e0, float e1, float x) {
    float den = (e1 - e0);
    if (den < 1e-6f) den = 1e-6f;
    float t = clamp_f((x - e0) / den, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static float interp_ramp(float L, const float *stops, const float *vals, int n) {
    if (L <= stops[0]) return vals[0];
    if (L >= stops[n - 1]) return vals[n - 1];
    for (int i = 0; i < n - 1; ++i) {
        if (L <= stops[i + 1]) {
            float t = (L - stops[i]) / (stops[i + 1] - stops[i]);
            return vals[i] + (vals[i + 1] - vals[i]) * t;
        }
    }
    return vals[n - 1];
}

/* Exact V3 Palette (Normal=0, Hover=1, Click=2) */
static void recolor_v3_rgb(const uint8_t *src_rgb, int w, int h, int state_idx, float *dst_rgb_f) {
    static const float bl[6] = { 0.08f, 0.22f, 0.36f, 0.52f, 0.72f, 0.92f };
    static const float tl[4] = { 0.45f, 0.64f, 0.82f, 0.98f };
    static const float br[3][3][6] = {
        { { 22, 38, 66, 124, 178, 218 }, { 26, 45, 74, 128, 174, 214 }, { 18, 32, 52, 74, 94, 134 } },
        { { 36, 62, 108, 156, 198, 232 }, { 14, 24, 42, 76, 136, 206 }, { 44, 72, 122, 166, 200, 216 } },
        { { 24, 42, 74, 124, 198, 232 }, { 10, 16, 28, 68, 184, 222 }, { 30, 50, 86, 126, 98, 136 } }
    };
    static const float tr[3][3][4] = {
        { { 136, 206, 234, 248 }, { 138, 212, 238, 250 }, { 66, 114, 148, 176 } },
        { { 192, 246, 255, 255 }, { 158, 230, 248, 255 }, { 66, 122, 168, 206 } },
        { { 168, 226, 246, 255 }, { 142, 214, 238, 248 }, { 58, 116, 152, 182 } }
    };
    int s = (state_idx < 0) ? 0 : (state_idx > 2 ? 2 : state_idx);
    int np = w * h;
    for (int i = 0; i < np; ++i) {
        float r = (float)src_rgb[i * 3 + 0];
        float g = (float)src_rgb[i * 3 + 1];
        float b = (float)src_rgb[i * 3 + 2];
        float L = clamp_f((0.299f * r + 0.587f * g + 0.114f * b) / 255.0f, 0.0f, 1.0f);
        float max_r = (r > 1.0f) ? r : 1.0f;
        float w_gold = smoothstep_f(0.50f, 0.72f, L)
                     * smoothstep_f(0.44f, 0.68f, g / max_r)
                     * (1.0f - smoothstep_f(0.45f, 0.80f, b / max_r));
        for (int c = 0; c < 3; ++c) {
            float bc = interp_ramp(L, bl, br[s][c], 6);
            float tc = interp_ramp(L, tl, tr[s][c], 4);
            dst_rgb_f[i * 3 + c] = clamp_f(bc * (1.0f - w_gold) + tc * w_gold, 0.0f, 255.0f);
        }
    }
}

static void recolor_v3_rgb_u8(const uint8_t *src_rgb, int src_w, int x0, int w, int h, int state_idx, uint8_t *dst_rgb) {
    uint8_t *crop = (uint8_t *)malloc((size_t)w * (size_t)h * 3u);
    float *tmp = (float *)malloc((size_t)w * (size_t)h * 3u * sizeof(float));
    if (!crop || !tmp) { free(crop); free(tmp); return; }
    for (int y = 0; y < h; ++y) {
        memcpy(crop + (size_t)y * (size_t)w * 3u,
               src_rgb + ((size_t)y * (size_t)src_w + (size_t)x0) * 3u,
               (size_t)w * 3u);
    }
    recolor_v3_rgb(crop, w, h, state_idx, tmp);
    for (int i = 0; i < w * h * 3; ++i) dst_rgb[i] = clamp_u8(tmp[i]);
    free(crop);
    free(tmp);
}

static void make_blend_window(int ps, float *win) {
    if (ps == 2) {
        for (int i = 0; i < 4; ++i) win[i] = 1.0f;
        return;
    }
    float w1[16];
    if (ps == 4) {
        w1[0] = 0.06f; w1[1] = 1.0f; w1[2] = 1.0f; w1[3] = 0.06f;
    } else {
        for (int i = 0; i < ps; ++i) {
            float t = 0.25f + (float)i * ((float)M_PI - 0.50f) / (float)(ps - 1);
            w1[i] = powf(sinf(t), 0.8f);
        }
    }
    for (int y = 0; y < ps; ++y) {
        for (int x = 0; x < ps; ++x) {
            win[y * ps + x] = w1[y] * w1[x];
        }
    }
}

/* Matches export_ach_c99_recipes.py apply_xform_2d:
 * Forward order: rot90_ccw (bit2), flip_v (bit1), flip_h (bit0), invert (bit3).
 * So to read output (ly, lx), invert steps in reverse order: flip_h -> flip_v -> rot90_ccw^-1. */
static void map_xform_coord(int ly, int lx, int ps, uint8_t xf, int *out_iy, int *out_ix) {
    int y = ly, x = lx;
    if (xf & 1u) x = ps - 1 - x;
    if (xf & 2u) y = ps - 1 - y;
    if (xf & 4u) {
        /* rot90 CCW: rot[y, x] = src[x, ps-1-y] */
        int ty = x;
        int tx = ps - 1 - y;
        y = ty; x = tx;
    }
    *out_iy = y;
    *out_ix = x;
}

typedef struct {
    int w, h;
    uint8_t *rgb;
} AchRgbDonor;

typedef struct {
    int w, h;
    uint8_t *gray;
} AchAlphaDonor;

static bool apply_rgb_pass(
    float *canvas, int cw, int ch,
    const AchRgbDonor *donors, int n_donors,
    int ps, int blend_over, uint8_t flags, uint32_t op_count,
    const uint8_t *payload, size_t payload_len, size_t *out_consumed
) {
    if (ps <= 0 || ps > 16) return false;
    if (op_count == 0) { *out_consumed = 0; return true; }
    bool soa = (flags & 1u) != 0;
    size_t need = (size_t)op_count * 16u;
    if (payload_len < need) return false;

    const uint8_t *p_dy = payload;
    const uint8_t *p_dx = p_dy + (size_t)op_count * 2u;
    const uint8_t *p_di = p_dx + (size_t)op_count * 2u;
    const uint8_t *p_xf = p_di + (size_t)op_count;
    const uint8_t *p_sy = p_xf + (size_t)op_count;
    const uint8_t *p_sx = p_sy + (size_t)op_count * 2u;
    const uint8_t *p_tm0 = p_sx + (size_t)op_count * 2u;
    const uint8_t *p_tm1 = p_tm0 + (size_t)op_count;
    const uint8_t *p_tm2 = p_tm1 + (size_t)op_count;
    const uint8_t *p_g0  = p_tm2 + (size_t)op_count;
    const uint8_t *p_g1  = p_g0 + (size_t)op_count;
    const uint8_t *p_g2  = p_g1 + (size_t)op_count;

    size_t np = (size_t)cw * (size_t)ch;
    float *out_acc = (float *)calloc(np * 3u, sizeof(float));
    float *w_acc   = (float *)calloc(np, sizeof(float));
    if (!out_acc || !w_acc) { free(out_acc); free(w_acc); return false; }

    float win[16 * 16];
    float patch[16 * 16 * 3];
    make_blend_window(ps, win);
    int P = ps * ps;

    for (uint32_t i = 0; i < op_count; ++i) {
        int dy, dx, donor_id, sy, sx;
        uint8_t xf, tm[3], gq[3];
        if (soa) {
            dy = (int)rd_u16(p_dy + i * 2u);
            dx = (int)rd_u16(p_dx + i * 2u);
            donor_id = (int)p_di[i];
            xf = p_xf[i];
            sy = (int)rd_u16(p_sy + i * 2u);
            sx = (int)rd_u16(p_sx + i * 2u);
            tm[0] = p_tm0[i]; tm[1] = p_tm1[i]; tm[2] = p_tm2[i];
            gq[0] = p_g0[i];  gq[1] = p_g1[i];  gq[2] = p_g2[i];
        } else {
            const uint8_t *op = payload + (size_t)i * 16u;
            dy = (int)rd_u16(op + 0); dx = (int)rd_u16(op + 2);
            donor_id = (int)op[4]; xf = op[5];
            sy = (int)rd_u16(op + 6); sx = (int)rd_u16(op + 8);
            tm[0] = op[10]; tm[1] = op[11]; tm[2] = op[12];
            gq[0] = op[13]; gq[1] = op[14]; gq[2] = op[15];
        }
        if (donor_id < 0 || donor_id >= n_donors || !donors[donor_id].rgb) continue;
        if (dy < 0 || dx < 0 || dy + ps > ch || dx + ps > cw) continue;
        const AchRgbDonor *dn = &donors[donor_id];
        if (sy < 0 || sx < 0 || sy + ps > dn->h || sx + ps > dn->w) continue;

        float dm[3] = { 0.0f, 0.0f, 0.0f };
        for (int ly = 0; ly < ps; ++ly) {
            for (int lx = 0; lx < ps; ++lx) {
                int iy, ix;
                map_xform_coord(ly, lx, ps, xf, &iy, &ix);
                const uint8_t *sp = dn->rgb + ((size_t)(sy + iy) * (size_t)dn->w + (size_t)(sx + ix)) * 3u;
                int pi = (ly * ps + lx) * 3;
                patch[pi + 0] = (float)sp[0]; dm[0] += patch[pi + 0];
                patch[pi + 1] = (float)sp[1]; dm[1] += patch[pi + 1];
                patch[pi + 2] = (float)sp[2]; dm[2] += patch[pi + 2];
            }
        }
        float invP = 1.0f / (float)P;
        dm[0] *= invP; dm[1] *= invP; dm[2] *= invP;
        float gf[3] = { (float)gq[0] * 0.01f, (float)gq[1] * 0.01f, (float)gq[2] * 0.01f };
        float tmf[3] = { (float)tm[0], (float)tm[1], (float)tm[2] };

        for (int ly = 0; ly < ps; ++ly) {
            for (int lx = 0; lx < ps; ++lx) {
                float w = win[ly * ps + lx];
                size_t dst_i = (size_t)(dy + ly) * (size_t)cw + (size_t)(dx + lx);
                int pi = (ly * ps + lx) * 3;
                w_acc[dst_i] += w;
                for (int c = 0; c < 3; ++c) {
                    float val = clamp_f((patch[pi + c] - dm[c]) * gf[c] + tmf[c], 0.0f, 255.0f);
                    out_acc[dst_i * 3u + c] += val * w;
                }
            }
        }
    }

    for (size_t i = 0; i < np; ++i) {
        float w = w_acc[i];
        if (w > 1e-5f) {
            float inv = 1.0f / w;
            if (blend_over) {
                float bw = (w < 1.0f) ? w : 1.0f;
                for (int c = 0; c < 3; ++c) {
                    float rv = out_acc[i * 3u + c] * inv;
                    canvas[i * 3u + c] = canvas[i * 3u + c] * (1.0f - bw) + rv * bw;
                }
            } else {
                for (int c = 0; c < 3; ++c) {
                    canvas[i * 3u + c] = out_acc[i * 3u + c] * inv;
                }
            }
        }
    }

    free(out_acc);
    free(w_acc);
    *out_consumed = need;
    return true;
}

static int build_grid_1d(int dim, int ps, int step, int *out, int cap) {
    int mx = dim - ps;
    if (mx < 0) return 0;
    int n = 0;
    for (int v = 0; v <= mx && n < cap; v += step) out[n++] = v;
    if (n > 0 && out[n - 1] != mx && n < cap) out[n++] = mx;
    return n;
}

static bool apply_alpha_pass(
    float *alpha, int cw, int ch,
    const AchAlphaDonor *donors, int n_donors,
    int ps, int step, int mode, uint8_t flags, uint32_t op_count,
    const uint8_t *payload, size_t payload_len, size_t *out_consumed
) {
    (void)flags;
    if (ps <= 0 || ps > 16 || step <= 0) return false;
    size_t consumed = 0;
    int ys[256], xs[256];
    int ny = 0, nx = 0;
    const uint8_t *tag_bytes = NULL;
    if (mode == 0) {
        ny = build_grid_1d(ch, ps, step, ys, 256);
        nx = build_grid_1d(cw, ps, step, xs, 256);
        size_t n_cells = (size_t)ny * (size_t)nx;
        size_t tb = (n_cells + 3u) / 4u;
        if (payload_len < tb) return false;
        tag_bytes = payload;
        consumed += tb;
    }
    size_t ops_bytes = (size_t)op_count * 10u;
    if (payload_len < consumed + ops_bytes) return false;

    const uint8_t *ops_base = payload + consumed;
    const uint8_t *p_dy = ops_base;
    const uint8_t *p_dx = p_dy + (size_t)op_count * 2u;
    const uint8_t *p_di = p_dx + (size_t)op_count * 2u;
    const uint8_t *p_xf = p_di + (size_t)op_count;
    const uint8_t *p_sy = p_xf + (size_t)op_count;
    const uint8_t *p_sx = p_sy + (size_t)op_count * 2u;

    if (mode == 1) {
        for (uint32_t i = 0; i < op_count; ++i) {
            int dy = (int)rd_u16(p_dy + i * 2u);
            int dx = (int)rd_u16(p_dx + i * 2u);
            int did = (int)p_di[i];
            uint8_t xf = p_xf[i];
            int sy = (int)rd_u16(p_sy + i * 2u);
            int sx = (int)rd_u16(p_sx + i * 2u);
            if (did < 0 || did >= n_donors || !donors[did].gray) continue;
            const AchAlphaDonor *dn = &donors[did];
            if (dy + ps > ch || dx + ps > cw || sy + ps > dn->h || sx + ps > dn->w) continue;
            for (int ly = 0; ly < ps; ++ly) {
                for (int lx = 0; lx < ps; ++lx) {
                    int iy, ix;
                    map_xform_coord(ly, lx, ps, xf, &iy, &ix);
                    float v = (float)dn->gray[(size_t)(sy + iy) * (size_t)dn->w + (size_t)(sx + ix)];
                    if (xf & 8u) v = 255.0f - v;
                    alpha[(size_t)(dy + ly) * (size_t)cw + (size_t)(dx + lx)] = v;
                }
            }
        }
        *out_consumed = consumed + ops_bytes;
        return true;
    }

    size_t np = (size_t)cw * (size_t)ch;
    float *out_acc = (float *)calloc(np, sizeof(float));
    float *w_acc   = (float *)calloc(np, sizeof(float));
    if (!out_acc || !w_acc) { free(out_acc); free(w_acc); return false; }

    float win[16 * 16];
    make_blend_window(ps, win);
    uint32_t ci = 0;
    for (int ry = 0; ry < ny; ++ry) {
        int dy = ys[ry];
        for (int rx = 0; rx < nx; ++rx) {
            int dx = xs[rx];
            size_t cell = (size_t)ry * (size_t)nx + (size_t)rx;
            uint8_t tag = (tag_bytes[cell >> 2] >> ((cell & 3u) * 2u)) & 3u;
            if (tag == 1u) {
                for (int ly = 0; ly < ps; ++ly) {
                    for (int lx = 0; lx < ps; ++lx) {
                        float w = win[ly * ps + lx];
                        size_t di = (size_t)(dy + ly) * (size_t)cw + (size_t)(dx + lx);
                        out_acc[di] += 255.0f * w;
                        w_acc[di] += w;
                    }
                }
            } else if (tag == 0u) {
                for (int ly = 0; ly < ps; ++ly) {
                    for (int lx = 0; lx < ps; ++lx) {
                        size_t di = (size_t)(dy + ly) * (size_t)cw + (size_t)(dx + lx);
                        w_acc[di] += win[ly * ps + lx];
                    }
                }
            } else if (tag == 2u && ci < op_count) {
                int did = (int)p_di[ci];
                uint8_t xf = p_xf[ci];
                int sy = (int)rd_u16(p_sy + ci * 2u);
                int sx = (int)rd_u16(p_sx + ci * 2u);
                ci++;
                if (did >= 0 && did < n_donors && donors[did].gray) {
                    const AchAlphaDonor *dn = &donors[did];
                    if (sy + ps <= dn->h && sx + ps <= dn->w) {
                        for (int ly = 0; ly < ps; ++ly) {
                            for (int lx = 0; lx < ps; ++lx) {
                                int iy, ix;
                                map_xform_coord(ly, lx, ps, xf, &iy, &ix);
                                float v = (float)dn->gray[(size_t)(sy + iy) * (size_t)dn->w + (size_t)(sx + ix)];
                                if (xf & 8u) v = 255.0f - v;
                                float w = win[ly * ps + lx];
                                size_t di = (size_t)(dy + ly) * (size_t)cw + (size_t)(dx + lx);
                                out_acc[di] += v * w;
                                w_acc[di] += w;
                            }
                        }
                    }
                }
            }
        }
    }
    for (size_t i = 0; i < np; ++i) {
        float v = (w_acc[i] > 1e-5f) ? (out_acc[i] / w_acc[i]) : 0.0f;
        if (v < 5.0f) v = 0.0f;
        else if (v > 250.0f) v = 255.0f;
        alpha[i] = v;
    }
    free(out_acc);
    free(w_acc);
    *out_consumed = consumed + ops_bytes;
    return true;
}

/* Gaussian blur helper (sigma ~0.55-0.6) */
static int reflect_i(int i, int n) {
    if (n <= 1) return 0;
    while (i < 0 || i >= n) {
        if (i < 0) i = -i;
        if (i >= n) i = 2 * (n - 1) - i;
    }
    return i;
}

static void gauss_blur_gray_f32(const float *src, float *dst, int w, int h, float sigma) {
    int r = (int)ceilf(3.0f * sigma);
    if (r < 1) r = 1;
    if (r > 8) r = 8;
    float k[17], ks = 0.0f;
    for (int i = -r; i <= r; ++i) {
        float v = expf(-0.5f * ((float)i / sigma) * ((float)i / sigma));
        k[i + r] = v;
        ks += v;
    }
    for (int i = 0; i <= 2 * r; ++i) k[i] /= ks;
    float *tmp = (float *)malloc((size_t)w * (size_t)h * sizeof(float));
    if (!tmp) { memcpy(dst, src, (size_t)w * (size_t)h * sizeof(float)); return; }
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float acc = 0.0f;
            for (int t = -r; t <= r; ++t) acc += k[t + r] * src[y * w + reflect_i(x + t, w)];
            tmp[y * w + x] = acc;
        }
    }
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float acc = 0.0f;
            for (int t = -r; t <= r; ++t) acc += k[t + r] * tmp[reflect_i(y + t, h) * w + x];
            dst[y * w + x] = acc;
        }
    }
    free(tmp);
}

static void morph3_u8(const uint8_t *src, uint8_t *dst, int w, int h, int is_dilate) {
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uint8_t val = is_dilate ? 0u : 1u;
            for (int dy = -1; dy <= 1; ++dy) {
                int yy = y + dy;
                for (int dx = -1; dx <= 1; ++dx) {
                    int xx = x + dx;
                    uint8_t p = (yy >= 0 && yy < h && xx >= 0 && xx < w) ? src[yy * w + xx] : 0u;
                    if (is_dilate) val |= p;
                    else val &= p;
                }
            }
            dst[y * w + x] = val;
        }
    }
}

bool zc_ach_build_interior_mask(const uint8_t *bg_rgb, int w, int h, uint8_t *out_mask, uint8_t *out_overlay_rgba) {
    if (!bg_rgb || w <= 0 || h <= 0 || !out_mask) return false;
    size_t np = (size_t)w * (size_t)h;
    uint8_t *allowed = (uint8_t *)calloc(np, 1);
    uint8_t *vis     = (uint8_t *)calloc(np, 1);
    uint8_t *dil     = (uint8_t *)calloc(np, 1);
    uint8_t *closed  = (uint8_t *)calloc(np, 1);
    uint8_t *trimmed = (uint8_t *)calloc(np, 1);
    float *trim_f    = (float *)malloc(np * sizeof(float));
    float *soft_f    = (float *)malloc(np * sizeof(float));
    int *queue       = (int *)malloc(np * sizeof(int));
    if (!allowed || !vis || !dil || !closed || !trimmed || !trim_f || !soft_f || !queue) {
        free(allowed); free(vis); free(dil); free(closed); free(trimmed); free(trim_f); free(soft_f); free(queue);
        return false;
    }

    for (int y = 0; y < h; ++y) {
        if (y < 54 || y >= 464) continue;
        for (int x = 0; x < w; ++x) {
            if (x < 13 || x >= 627) continue;
            size_t idx = (size_t)y * (size_t)w + (size_t)x;
            int r = (int)bg_rgb[idx * 3u + 0];
            int g = (int)bg_rgb[idx * 3u + 1];
            int b = (int)bg_rgb[idx * 3u + 2];
            int is_border = ((r - b) > 14) || (r > 86) || (g > 88);
            allowed[idx] = is_border ? 0u : 1u;
        }
    }

    int sy = (h > 260) ? 260 : (h / 2);
    int sx = (w > 320) ? 320 : (w / 2);
    if (allowed[sy * w + sx]) {
        size_t qh = 0, qt = 0;
        vis[sy * w + sx] = 1u;
        queue[qt++] = sy * w + sx;
        while (qh < qt) {
            int cur = queue[qh++];
            int cy = cur / w, cx = cur % w;
            if (cy > 0)     { int ni = cur - w; if (!vis[ni] && allowed[ni]) { vis[ni] = 1u; queue[qt++] = ni; } }
            if (cy + 1 < h) { int ni = cur + w; if (!vis[ni] && allowed[ni]) { vis[ni] = 1u; queue[qt++] = ni; } }
            if (cx > 0)     { int ni = cur - 1; if (!vis[ni] && allowed[ni]) { vis[ni] = 1u; queue[qt++] = ni; } }
            if (cx + 1 < w) { int ni = cur + 1; if (!vis[ni] && allowed[ni]) { vis[ni] = 1u; queue[qt++] = ni; } }
        }
    }

    morph3_u8(vis, dil, w, h, 1);
    morph3_u8(dil, closed, w, h, 0);
    morph3_u8(closed, trimmed, w, h, 0);

    for (size_t i = 0; i < np; ++i) trim_f[i] = trimmed[i] ? 255.0f : 0.0f;
    gauss_blur_gray_f32(trim_f, soft_f, w, h, 0.55f);

    for (size_t i = 0; i < np; ++i) {
        float v = soft_f[i];
        if (v < 8.0f) v = 0.0f;
        else if (v > 247.0f) v = 255.0f;
        uint8_t mv = closed[i] ? clamp_u8(v) : 0u;
        out_mask[i] = mv;
        if (out_overlay_rgba) {
            out_overlay_rgba[i * 4u + 0] = bg_rgb[i * 3u + 0];
            out_overlay_rgba[i * 4u + 1] = bg_rgb[i * 3u + 1];
            out_overlay_rgba[i * 4u + 2] = bg_rgb[i * 3u + 2];
            out_overlay_rgba[i * 4u + 3] = (uint8_t)(255u - mv);
        }
    }

    free(allowed); free(vis); free(dil); free(closed); free(trimmed); free(trim_f); free(soft_f); free(queue);
    return true;
}

/* Exact v2.2 mathematical Hover/Click pedestal transform from Normal cel (128x192) */
static int pt_in_poly(float x, float y, const float *px, const float *py, int n) {
    int inside = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        if (((py[i] > y) != (py[j] > y)) &&
            (x < (px[j] - px[i]) * (y - py[i]) / (py[j] - py[i] + 1e-6f) + px[i])) {
            inside = !inside;
        }
    }
    return inside;
}

static void derive_trophy_state(const float *base_rgb, const float *base_a, int ti, int is_click, float *out_rgb, float *out_a) {
    (void)ti;
    const int CW = 128, CH = 192;
    const size_t np = (size_t)CW * (size_t)CH;
    const float SCALE = 0.595f;
    static const float k_px[8] = { 8, 46, 122, 156, 156, 60, 52, 8 };
    static const float k_py[8] = { 170, 156, 156, 185, 246, 268, 267, 226 };
    float po_px[8], po_py[8];
    for (int k = 0; k < 8; ++k) {
        po_px[k] = k_px[k] * SCALE + 10.0f;
        po_py[k] = k_py[k] * SCALE + 6.0f;
    }

    float *bg_grass     = (float *)calloc(np, sizeof(float));
    float *fg_hold      = (float *)calloc(np, sizeof(float));
    float *statue_m     = (float *)calloc(np, sizeof(float));
    float *stone_raw    = (float *)calloc(np, sizeof(float));
    float *stone_box_m  = (float *)calloc(np, sizeof(float));
    float *letter_raw   = (float *)calloc(np, sizeof(float));
    float *letter_m     = (float *)calloc(np, sizeof(float));
    float *teal_raw     = (float *)calloc(np, sizeof(float));
    float *teal_soft    = (float *)calloc(np, sizeof(float));
    float *plinth_m     = (float *)calloc(np, sizeof(float));
    float *moving_m     = (float *)calloc(np, sizeof(float));
    float *body_rgb     = (float *)calloc(np * 3u, sizeof(float));
    float *sh_rgb       = (float *)calloc(np * 3u, sizeof(float));
    float *sh_a         = (float *)calloc(np, sizeof(float));
    if (!bg_grass || !fg_hold || !statue_m || !stone_raw || !stone_box_m ||
        !letter_raw || !letter_m || !teal_raw || !teal_soft || !plinth_m ||
        !moving_m || !body_rgb || !sh_rgb || !sh_a) {
        free(bg_grass); free(fg_hold); free(statue_m); free(stone_raw); free(stone_box_m);
        free(letter_raw); free(letter_m); free(teal_raw); free(teal_soft); free(plinth_m);
        free(moving_m); free(body_rgb); free(sh_rgb); free(sh_a);
        return;
    }

    for (int y = 0; y < CH; ++y) {
        float yy = (float)(288 + y);
        float cy = ((float)y - 6.0f) / SCALE;
        for (int x = 0; x < CW; ++x) {
            float xx = (float)(8 + x);
            float cx = ((float)x - 10.0f) / SCALE;
            size_t i = (size_t)y * (size_t)CW + (size_t)x;
            float lip_v = (xx <= 57.0f)
                ? (394.0f + (412.0f - 394.0f) * (xx - 30.0f) / 27.0f)
                : (412.0f + (404.0f - 412.0f) * (xx - 57.0f) / 54.0f);
            float pv;
            if (xx <= 51.0f) pv = 432.0f + (451.0f - 432.0f) * (xx - 30.0f) / 21.0f;
            else if (xx <= 57.0f) pv = 451.0f + (453.0f - 451.0f) / 6.0f * (xx - 51.0f);
            else pv = 453.0f + (441.0f - 453.0f) * (xx - 57.0f) / 55.0f;

            float lip_can = (cx <= 58.0f)
                ? (169.0f + 33.0f * (cx - 12.0f) / 46.0f)
                : (202.0f - 15.0f * (cx - 58.0f) / 94.0f);

            float r = base_rgb[i * 3u + 0], g = base_rgb[i * 3u + 1], b = base_rgb[i * 3u + 2];
            float ba = base_a[i] / 255.0f;
            int is_gr = ((g - b) >= 24.0f) && (g >= r + 6.0f) && (b < 75.0f) && (r < 145.0f);
            int is_dg = (r < 48.0f) && (g < 64.0f) && (b < 26.0f) && (g >= b + 10.0f);
            int in_f = (xx >= 29.0f && xx <= 113.0f && yy >= lip_v + 1.0f && yy <= pv + 0.5f);
            int fg_gr = (is_gr || is_dg) && !in_f && (xx >= 16.0f && xx <= 126.0f && yy >= 414.0f);
            int bg_gr = ((is_gr || is_dg) && yy >= 418.0f) || (yy > pv + 14.0f);
            bg_grass[i] = bg_gr ? ba : 0.0f;
            fg_hold[i] = fg_gr ? ba : 0.0f;
            float gm = (fg_hold[i] > bg_grass[i]) ? fg_hold[i] : bg_grass[i];
            statue_m[i] = clamp_f(ba * (1.0f - gm), 0.0f, 1.0f);

            stone_raw[i] = (cy >= lip_can + 1.5f && pt_in_poly((float)x, (float)y, po_px, po_py, 8)) ? 1.0f : 0.0f;
            int is_gl = (cx >= 54.0f && cx <= 152.0f && cy >= 194.0f && cy <= 262.0f &&
                         r > b * 1.15f && r >= g * 0.94f && r > 78.0f && g > 60.0f);
            letter_raw[i] = is_gl ? 1.0f : 0.0f;
            int is_neutral_silver = (r > 145.0f && g > 145.0f && b > 145.0f &&
                                     fabsf(g - r) < 16.0f && fabsf(b - g) < 18.0f);
            int is_teal = ((g - r) >= 6.0f) && (g >= b - 2.0f) && (r < 165.0f) && !is_neutral_silver;
            int upper_collar = (cy < (lip_can + 3.0f));
            int not_metal = !upper_collar ||
                ((b <= g + 3.0f) && !is_neutral_silver);
            teal_raw[i] = (is_teal && not_metal && cy >= lip_can + 1.5f) ? 1.0f : 0.0f;
        }
    }

    gauss_blur_gray_f32(stone_raw, stone_box_m, CW, CH, 0.55f);
    gauss_blur_gray_f32(letter_raw, letter_m, CW, CH, 0.35f);
    gauss_blur_gray_f32(teal_raw, teal_soft, CW, CH, 0.55f);

    for (int y = 0; y < CH; ++y) {
        float cy = ((float)y - 6.0f) / SCALE;
        for (int x = 0; x < CW; ++x) {
            float cx = ((float)x - 10.0f) / SCALE;
            size_t i = (size_t)y * (size_t)CW + (size_t)x;
            float r = base_rgb[i * 3u + 0], g = base_rgb[i * 3u + 1], b = base_rgb[i * 3u + 2];
            float lum = 0.299f * r + 0.587f * g + 0.114f * b;

            float lip_can = (cx <= 58.0f)
                ? (169.0f + 33.0f * (cx - 12.0f) / 46.0f)
                : (202.0f - 15.0f * (cx - 58.0f) / 94.0f);
            float plinth_can;
            if (cx <= 52.0f) plinth_can = 225.0f + 41.0f * (cx - 10.0f) / 42.0f;
            else if (cx <= 60.0f) plinth_can = 266.0f + 1.0f * (cx - 52.0f) / 8.0f;
            else plinth_can = 267.0f - 22.0f * (cx - 60.0f) / 94.0f;

            float let_m = clamp_f(letter_m[i] * clamp_f((r - b) / 14.0f, 0.0f, 1.0f), 0.0f, 1.0f);
            int is_neutral_silver = (r > 145.0f && g > 145.0f && b > 145.0f &&
                                     fabsf(g - r) < 16.0f && fabsf(b - g) < 18.0f);
            int upper_collar = (cy < (lip_can + 3.0f));
            int not_metal = !upper_collar || ((b <= g + 3.0f) && !is_neutral_silver);
            float below_front = clamp_f((cy - (lip_can + 1.5f)) / 2.0f, 0.0f, 1.0f) * (not_metal ? 1.0f : 0.0f);
            float bf_nl = below_front * (1.0f - let_m);
            float face_gate = ((teal_soft[i] > bf_nl) ? teal_soft[i] : bf_nl) * (is_neutral_silver ? 0.0f : 1.0f);
            float below_seam = clamp_f(((plinth_can + 0.5f) - cy) / 1.4f, 0.0f, 1.0f);

            float sf_m = (cy >= lip_can + 1.5f)
                ? clamp_f(stone_box_m[i] * face_gate * below_seam * (1.0f - let_m) * statue_m[i], 0.0f, 1.0f)
                : 0.0f;
            float pl_m = clamp_f(statue_m[i] * clamp_f((cy - (plinth_can + 0.3f)) / 1.5f, 0.0f, 1.0f), 0.0f, 1.0f);
            plinth_m[i] = pl_m;
            moving_m[i] = clamp_f(statue_m[i] * (1.0f - pl_m), 0.0f, 1.0f);

            float upper_m = clamp_f(((lip_can + 1.0f) - cy) / 1.5f, 0.0f, 1.0f) * (1.0f - sf_m);
            float lm = (cy >= lip_can - 1.0f) ? let_m : 0.0f;

            float nr, ng, nb, ur, ug, ub, lr, lg, lb;
            if (!is_click) {
                nr = clamp_f(1.18f * lum + 5.0f, 0.0f, 255.0f);
                ng = clamp_f(0.68f * lum - 1.0f, 0.0f, 255.0f);
                nb = clamp_f(0.98f * lum + 6.0f, 0.0f, 255.0f);
                ur = clamp_f(r * 1.08f + 2.0f, 0.0f, 255.0f);
                ug = clamp_f(g * 1.07f + 2.0f, 0.0f, 255.0f);
                ub = clamp_f(b * 1.04f + 2.0f, 0.0f, 255.0f);
                lr = clamp_f(r * 1.06f, 0.0f, 255.0f);
                lg = clamp_f(g * 1.04f, 0.0f, 255.0f);
                lb = clamp_f(b * 1.01f, 0.0f, 255.0f);
            } else {
                nr = clamp_f(0.90f * lum + 3.0f, 0.0f, 255.0f);
                ng = clamp_f(0.50f * lum, 0.0f, 255.0f);
                nb = clamp_f(0.74f * lum + 3.0f, 0.0f, 255.0f);
                ur = clamp_f(r * 0.90f, 0.0f, 255.0f);
                ug = clamp_f(g * 0.90f, 0.0f, 255.0f);
                ub = clamp_f(b * 0.90f, 0.0f, 255.0f);
                lr = ur; lg = ug; lb = ub;
            }
            float cr = r * (1.0f - upper_m) + ur * upper_m;
            float cg = g * (1.0f - upper_m) + ug * upper_m;
            float cb = b * (1.0f - upper_m) + ub * upper_m;
            cr = cr * (1.0f - sf_m) + nr * sf_m;
            cg = cg * (1.0f - sf_m) + ng * sf_m;
            cb = cb * (1.0f - sf_m) + nb * sf_m;
            cr = cr * (1.0f - lm) + lr * lm;
            cg = cg * (1.0f - lm) + lg * lm;
            cb = cb * (1.0f - lm) + lb * lm;
            body_rgb[i * 3u + 0] = cr;
            body_rgb[i * 3u + 1] = cg;
            body_rgb[i * 3u + 2] = cb;
        }
    }

    if (is_click) {
        for (int y = 2; y < CH; ++y) {
            memcpy(sh_rgb + (size_t)y * (size_t)CW * 3u,
                   body_rgb + (size_t)(y - 2) * (size_t)CW * 3u,
                   (size_t)CW * 3u * sizeof(float));
            memcpy(sh_a + (size_t)y * (size_t)CW,
                   moving_m + (size_t)(y - 2) * (size_t)CW,
                   (size_t)CW * sizeof(float));
        }
    }

    for (int y = 0; y < CH; ++y) {
        float cy = ((float)y - 6.0f) / SCALE;
        for (int x = 0; x < CW; ++x) {
            float cx = ((float)x - 10.0f) / SCALE;
            size_t i = (size_t)y * (size_t)CW + (size_t)x;
            float br = base_rgb[i * 3u + 0], bg = base_rgb[i * 3u + 1], bb = base_rgb[i * 3u + 2];
            float cr = br, cg = bg, cb = bb, ca = bg_grass[i];
            float oa;

            if (!is_click) {
                /* Keep Hover alpha 100% bit-identical to Inactive; only recolor statue/stone RGB. */
                float sm = statue_m[i];
                cr = br * (1.0f - sm) + body_rgb[i * 3u + 0] * sm;
                cg = bg * (1.0f - sm) + body_rgb[i * 3u + 1] * sm;
                cb = bb * (1.0f - sm) + body_rgb[i * 3u + 2] * sm;
                oa = base_a[i] / 255.0f;
            } else {
                float sa = sh_a[i];
                oa = sa + ca * (1.0f - sa);
                if (oa > 1e-6f) {
                    cr = (sh_rgb[i * 3u + 0] * sa + cr * ca * (1.0f - sa)) / oa;
                    cg = (sh_rgb[i * 3u + 1] * sa + cg * ca * (1.0f - sa)) / oa;
                    cb = (sh_rgb[i * 3u + 2] * sa + cb * ca * (1.0f - sa)) / oa;
                }
                ca = clamp_f(oa, 0.0f, 1.0f);

                float plinth_can;
                if (cx <= 52.0f) plinth_can = 225.0f + 41.0f * (cx - 10.0f) / 42.0f;
                else if (cx <= 60.0f) plinth_can = 266.0f + 1.0f * (cx - 52.0f) / 8.0f;
                else plinth_can = 267.0f - 22.0f * (cx - 60.0f) / 94.0f;
                float pl_m = plinth_m[i];
                float d_cr = (cy - (plinth_can + 0.8f)) / 1.8f;
                float crease = expf(-(d_cr * d_cr)) * pl_m;
                float pf = 0.95f * (1.0f - 0.34f * crease);
                oa = pl_m + ca * (1.0f - pl_m);
                if (oa > 1e-6f) {
                    cr = (clamp_f(br * pf, 0.0f, 255.0f) * pl_m + cr * ca * (1.0f - pl_m)) / oa;
                    cg = (clamp_f(bg * pf, 0.0f, 255.0f) * pl_m + cg * ca * (1.0f - pl_m)) / oa;
                    cb = (clamp_f(bb * pf, 0.0f, 255.0f) * pl_m + cb * ca * (1.0f - pl_m)) / oa;
                }
                ca = clamp_f(oa, 0.0f, 1.0f);

                float fa = fg_hold[i];
                oa = fa + ca * (1.0f - fa);
                if (oa > 1e-6f) {
                    cr = (br * 0.96f * fa + cr * ca * (1.0f - fa)) / oa;
                    cg = (bg * 0.96f * fa + cg * ca * (1.0f - fa)) / oa;
                    cb = (bb * 0.96f * fa + cb * ca * (1.0f - fa)) / oa;
                }
                /* Lock grass & plinth bottom alpha strictly equal to Inactive (row 0) on Click */
                float plinth_can_lock;
                if (cx <= 52.0f) plinth_can_lock = 225.0f + 41.0f * (cx - 10.0f) / 42.0f;
                else if (cx <= 60.0f) plinth_can_lock = 266.0f + 1.0f * (cx - 52.0f) / 8.0f;
                else plinth_can_lock = 267.0f - 22.0f * (cx - 60.0f) / 94.0f;
                if (cy >= plinth_can_lock - 1.0f || bg_grass[i] > 0.0f || fg_hold[i] > 0.0f || plinth_m[i] > 0.0f) {
                    oa = base_a[i] / 255.0f;
                }
            }
            out_rgb[i * 3u + 0] = clamp_f(cr, 0.0f, 255.0f);
            out_rgb[i * 3u + 1] = clamp_f(cg, 0.0f, 255.0f);
            out_rgb[i * 3u + 2] = clamp_f(cb, 0.0f, 255.0f);
            out_a[i] = clamp_f(oa, 0.0f, 1.0f) * 255.0f;
        }
    }

    free(bg_grass); free(fg_hold); free(statue_m); free(stone_raw); free(stone_box_m);
    free(letter_raw); free(letter_m); free(teal_raw); free(teal_soft); free(plinth_m);
    free(moving_m); free(body_rgb); free(sh_rgb); free(sh_a);
}

/* Repair isolated right-side notch, feather bottom edge with cos^2, and unify grass base across tiers 0..5 */
static void unify_trophy_grass_row0(uint8_t *sheet, int ti, int CW, int CH, int SW) {
    /* 1. Repair isolated notch dips inside grass silhouette (x=104..122, y=156..178) on tier 0 */
    if (ti == 0) {
        for (int pass = 0; pass < 2; ++pass) {
            for (int y = 156; y <= 178 && y < CH - 2; ++y) {
                for (int x = 104; x <= 122 && x < CW - 2; ++x) {
                    uint8_t *p = sheet + ((size_t)y * (size_t)SW + (size_t)x) * 4u;
                    int al = (int)sheet[((size_t)y * (size_t)SW + (size_t)(x - 3)) * 4u + 3];
                    int ar = (int)sheet[((size_t)y * (size_t)SW + (size_t)(x + 3)) * 4u + 3];
                    int au = (int)sheet[((size_t)(y - 3) * (size_t)SW + (size_t)x) * 4u + 3];
                    int ad = (int)sheet[((size_t)(y + 3) * (size_t)SW + (size_t)x) * 4u + 3];
                    if ((al > 180 && ar > 180) || (au > 180 && ad > 180)) {
                        int ma = (al + ar + au + ad) / 4;
                        if (p[3] < ma) {
                            const uint8_t *src = (al > ar)
                                ? sheet + ((size_t)y * (size_t)SW + (size_t)(x - 3)) * 4u
                                : sheet + ((size_t)y * (size_t)SW + (size_t)(x + 3)) * 4u;
                            p[0] = src[0]; p[1] = src[1]; p[2] = src[2];
                            p[3] = (uint8_t)ma;
                        }
                    }
                }
            }
        }
    }
    /* 2. Copy tier 0's cleaned grass base onto tiers 1..5 outside the gold plinth (y >= 158) */
    if (ti > 0) {
        for (int y = 158; y < CH; ++y) {
            for (int x = 0; x < CW; ++x) {
                int outside_plinth = (x < 22 || x > 106 || y >= 176);
                if (!outside_plinth) continue;
                const uint8_t *ref = sheet + ((size_t)y * (size_t)SW + (size_t)x) * 4u;
                uint8_t *dst = sheet + ((size_t)y * (size_t)SW + (size_t)(ti * CW + x)) * 4u;
                dst[0] = ref[0]; dst[1] = ref[1]; dst[2] = ref[2]; dst[3] = ref[3];
            }
        }
    }
    /* 3. Smooth cos^2 bottom edge feather on y=180..191 tapering to 0 at y=191 */
    for (int y = 180; y < CH; ++y) {
        float t = (float)(CH - 1 - y) / (float)(CH - 1 - 180);
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        float c = cosf((1.0f - t) * 1.5707963f);
        float w = c * c;
        for (int x = 0; x < CW; ++x) {
            uint8_t *p = sheet + ((size_t)y * (size_t)SW + (size_t)(ti * CW + x)) * 4u;
            p[3] = (uint8_t)((float)p[3] * w + 0.5f);
        }
    }
}

/* Bilinear resize for 8-bit grayscale mask */
static void resize_gray_bilinear(const uint8_t *src, int sw, int sh, int sx0, int cw, uint8_t *dst, int dw, int dh) {
    for (int y = 0; y < dh; ++y) {
        float fy = (dh > 1) ? ((float)y * (float)(sh - 1) / (float)(dh - 1)) : 0.0f;
        int y0 = (int)fy, y1 = (y0 + 1 < sh) ? y0 + 1 : y0;
        float wy = fy - (float)y0;
        for (int x = 0; x < dw; ++x) {
            float fx = (dw > 1) ? ((float)x * (float)(cw - 1) / (float)(dw - 1)) : 0.0f;
            int x0 = (int)fx, x1 = (x0 + 1 < cw) ? x0 + 1 : x0;
            float wx = fx - (float)x0;
            float v00 = (float)src[y0 * sw + sx0 + x0];
            float v01 = (float)src[y0 * sw + sx0 + x1];
            float v10 = (float)src[y1 * sw + sx0 + x0];
            float v11 = (float)src[y1 * sw + sx0 + x1];
            float v = (v00 * (1.0f - wx) + v01 * wx) * (1.0f - wy) +
                      (v10 * (1.0f - wx) + v11 * wx) * wy;
            dst[y * dw + x] = clamp_u8(v);
        }
    }
}

/* Deterministic rounded-rect SDF helper */
static float sdf_rounded_box(float px, float py, float x0, float y0, float x1, float y1, float r) {
    float cx = 0.5f * (x0 + x1), cy = 0.5f * (y0 + y1);
    float hx = 0.5f * (x1 - x0) - r, hy = 0.5f * (y1 - y0) - r;
    float dx = fabsf(px - cx) - hx, dy = fabsf(py - cy) - hy;
    float ax = (dx > 0.0f) ? dx : 0.0f;
    float ay = (dy > 0.0f) ? dy : 0.0f;
    float inside = (dx > dy) ? dx : dy;
    if (inside > 0.0f) inside = 0.0f;
    return sqrtf(ax * ax + ay * ay) + inside - r;
}

static void blend_px_rgba(uint8_t *dst, uint8_t r, uint8_t g, uint8_t b, float a) {
    if (a <= 0.001f) return;
    float da = (float)dst[3] / 255.0f;
    float oa = a + da * (1.0f - a);
    if (oa > 1e-5f) {
        dst[0] = clamp_u8(((float)r * a + (float)dst[0] * da * (1.0f - a)) / oa);
        dst[1] = clamp_u8(((float)g * a + (float)dst[1] * da * (1.0f - a)) / oa);
        dst[2] = clamp_u8(((float)b * a + (float)dst[2] * da * (1.0f - a)) / oa);
    }
    dst[3] = clamp_u8(oa * 255.0f);
}

static const uint8_t k_tier_main[6][3] = {
    {  96, 102,  92 }, { 205, 127,  50 }, { 192, 200, 212 },
    { 248, 204,  58 }, { 124, 232, 255 }, { 192, 116, 255 }
};
static const uint8_t k_tier_dark[6][3] = {
    {  58,  62,  56 }, { 118,  64,  22 }, { 102, 112, 126 },
    { 144, 102,  16 }, {  46, 124, 152 }, {  96,  42, 158 }
};
static const uint8_t k_tier_hi[6][3] = {
    { 132, 138, 126 }, { 242, 178, 104 }, { 238, 244, 250 },
    { 255, 242, 146 }, { 210, 248, 255 }, { 232, 192, 255 }
};

void zc_ach_build_locked_atlas(const uint8_t *src_rgba, int w, int h, uint8_t *dst_rgba) {
    int np = w * h;
    for (int i = 0; i < np; ++i) {
        float r = (float)src_rgba[i * 4 + 0];
        float g = (float)src_rgba[i * 4 + 1];
        float b = (float)src_rgba[i * 4 + 2];
        float ga = (0.299f * r + 0.587f * g + 0.114f * b) * 0.52f + 24.0f;
        dst_rgba[i * 4 + 0] = clamp_u8(ga * 0.90f);
        dst_rgba[i * 4 + 1] = clamp_u8(ga * 0.96f);
        dst_rgba[i * 4 + 2] = clamp_u8(ga * 0.84f);
        dst_rgba[i * 4 + 3] = src_rgba[i * 4 + 3];
    }
}

void zc_ach_build_tile_frames_44(uint8_t *out_rgba) {
    const int FW = 44, FH = 44, W = FW * 6;
    memset(out_rgba, 0, (size_t)W * (size_t)FH * 4u);
    for (int t = 0; t < 6; ++t) {
        for (int y = 0; y < FH; ++y) {
            for (int x = 0; x < FW; ++x) {
                float px = (float)x + 0.5f, py = (float)y + 0.5f;
                float d_out  = sdf_rounded_box(px, py, 0.0f, 0.0f, 44.0f, 44.0f, 6.0f);
                float d_mid  = sdf_rounded_box(px, py, 1.0f, 1.0f, 43.0f, 43.0f, 5.0f);
                float d_hi   = sdf_rounded_box(px, py, 2.0f, 2.0f, 42.0f, 42.0f, 4.0f);
                float d_hole = sdf_rounded_box(px, py, 3.0f, 3.0f, 41.0f, 41.0f, 4.0f);
                uint8_t *p = out_rgba + ((size_t)y * (size_t)W + (size_t)(t * FW + x)) * 4u;
                float a_out = clamp_f(0.5f - d_out, 0.0f, 1.0f);
                if (a_out > 0.0f) {
                    /* dark outline + fill */
                    blend_px_rgba(p, k_tier_dark[t][0], k_tier_dark[t][1], k_tier_dark[t][2], a_out);
                    if (d_out > -1.0f) blend_px_rgba(p, 18, 16, 14, clamp_f((d_out + 1.0f), 0.0f, 1.0f) * a_out);
                    float a_mid = clamp_f(0.5f - d_mid, 0.0f, 1.0f);
                    blend_px_rgba(p, k_tier_main[t][0], k_tier_main[t][1], k_tier_main[t][2], a_mid);
                    float a_hi = clamp_f(1.0f - fabsf(d_hi + 0.5f), 0.0f, 1.0f);
                    blend_px_rgba(p, k_tier_hi[t][0], k_tier_hi[t][1], k_tier_hi[t][2], a_hi * 0.85f);
                }
                float keep = clamp_f(d_hole + 0.5f, 0.0f, 1.0f);
                p[3] = clamp_u8((float)p[3] * keep);
            }
        }
    }
}

void zc_ach_build_tier_pips_8(uint8_t *out_rgba) {
    const int PW = 8, PH = 8, W = PW * 6;
    const int SS = 4; /* 4x supersampling = 32x32 */
    memset(out_rgba, 0, (size_t)W * (size_t)PH * 4u);
    for (int t = 0; t < 6; ++t) {
        for (int y = 0; y < PH; ++y) {
            for (int x = 0; x < PW; ++x) {
                float ar = 0, ag = 0, ab = 0, aa = 0;
                for (int sy = 0; sy < SS; ++sy) {
                    for (int sx = 0; sx < SS; ++sx) {
                        float fx = (float)(x * SS + sx) + 0.5f;
                        float fy = (float)(y * SS + sy) + 0.5f;
                        float dx = fx - 16.0f, dy = fy - 16.0f;
                        float d = sqrtf(dx * dx + dy * dy);
                        if (d > 14.5f) continue;
                        uint8_t sp[4] = { 0, 0, 0, 0 };
                        if (t == 0) {
                            if (d >= 11.5f) { sp[0]=74; sp[1]=78; sp[2]=68; sp[3]=255; }
                            else if (d >= 9.0f) { sp[0]=24; sp[1]=26; sp[2]=22; sp[3]=235; }
                            else { sp[0]=14; sp[1]=16; sp[2]=14; sp[3]=255; }
                        } else {
                            if (d >= 12.2f) { sp[0]=16; sp[1]=14; sp[2]=12; sp[3]=255; }
                            else if (d >= 10.5f) { sp[0]=k_tier_dark[t][0]; sp[1]=k_tier_dark[t][1]; sp[2]=k_tier_dark[t][2]; sp[3]=255; }
                            else { sp[0]=k_tier_main[t][0]; sp[1]=k_tier_main[t][1]; sp[2]=k_tier_main[t][2]; sp[3]=255; }
                            float hx = (fx - 11.5f) / 4.5f, hy = (fy - 10.0f) / 4.0f;
                            if (hx * hx + hy * hy <= 1.0f) {
                                sp[0]=k_tier_hi[t][0]; sp[1]=k_tier_hi[t][1]; sp[2]=k_tier_hi[t][2]; sp[3]=255;
                            }
                        }
                        float fa = (float)sp[3] / 255.0f;
                        ar += (float)sp[0] * fa; ag += (float)sp[1] * fa; ab += (float)sp[2] * fa; aa += fa;
                    }
                }
                uint8_t *p = out_rgba + ((size_t)y * (size_t)W + (size_t)(t * PW + x)) * 4u;
                if (aa > 0.001f) {
                    p[0] = clamp_u8(ar / aa);
                    p[1] = clamp_u8(ag / aa);
                    p[2] = clamp_u8(ab / aa);
                    p[3] = clamp_u8((aa / (float)(SS * SS)) * 255.0f);
                }
            }
        }
    }
}

/* Section descriptor record parsed sequentially from ZACR raw stream */
typedef struct {
    uint8_t  target_id;
    uint8_t  kind;
    uint16_t sub_idx;
    uint16_t width;
    uint16_t height;
    uint8_t  ps;
    uint8_t  step;
    uint8_t  mode_or_blend;
    uint8_t  flags;
    uint32_t op_count;
    const uint8_t *payload;
    size_t payload_len;
} RecipeSection;

static bool parse_sections(const uint8_t *raw, size_t raw_len, RecipeSection **out_secs, int *out_n) {
    if (raw_len < 20u || memcmp(raw, "ZACR", 4) != 0) return false;
    uint32_t ver = rd_u32(raw + 4);
    if (ver != 1u) return false;
    int cap = 128, n = 0;
    RecipeSection *secs = (RecipeSection *)malloc((size_t)cap * sizeof(RecipeSection));
    if (!secs) return false;

    size_t off = 20u;
    while (off + 16u <= raw_len) {
        if (n >= cap) {
            cap *= 2;
            RecipeSection *ns = (RecipeSection *)realloc(secs, (size_t)cap * sizeof(RecipeSection));
            if (!ns) { free(secs); return false; }
            secs = ns;
        }
        RecipeSection *s = &secs[n++];
        s->target_id = raw[off + 0];
        s->kind      = raw[off + 1];
        s->sub_idx   = rd_u16(raw + off + 2);
        s->width     = rd_u16(raw + off + 4);
        s->height    = rd_u16(raw + off + 6);
        s->ps        = raw[off + 8];
        s->step      = raw[off + 9];
        s->mode_or_blend = raw[off + 10];
        s->flags     = raw[off + 11];
        s->op_count  = rd_u32(raw + off + 12);
        off += 16u;
        s->payload = raw + off;

        size_t sz = 0;
        if (s->kind == 0u) {
            sz = (size_t)s->op_count * 16u;
        } else {
            if (s->mode_or_blend == 0u) {
                int ys[256], xs[256];
                int ny = build_grid_1d(s->height, s->ps, s->step, ys, 256);
                int nx = build_grid_1d(s->width, s->ps, s->step, xs, 256);
                sz += ((size_t)ny * (size_t)nx + 3u) / 4u;
            }
            sz += (size_t)s->op_count * 10u;
        }
        if (off + sz > raw_len) { free(secs); return false; }
        s->payload_len = sz;
        off += sz;
    }
    *out_secs = secs;
    *out_n = n;
    return true;
}

static const RecipeSection *find_sec(const RecipeSection *secs, int n, uint8_t tgt, uint8_t kind, uint16_t sub) {
    for (int i = 0; i < n; ++i) {
        if (secs[i].target_id == tgt && secs[i].kind == kind && secs[i].sub_idx == sub) {
            return &secs[i];
        }
    }
    return NULL;
}

static void resize_rgb_box_sample(const uint8_t *src, int sw, int sh,
                                  int sx0, int sy0, int crop_w, int crop_h,
                                  uint8_t *dst, int dw, int dh) {
    for (int y = 0; y < dh; ++y) {
        float fy0 = (float)y * (float)crop_h / (float)dh;
        float fy1 = (float)(y + 1) * (float)crop_h / (float)dh;
        int iy0 = (int)floorf(fy0);
        int iy1 = (int)ceilf(fy1);
        if (iy1 <= iy0) iy1 = iy0 + 1;
        for (int x = 0; x < dw; ++x) {
            float fx0 = (float)x * (float)crop_w / (float)dw;
            float fx1 = (float)(x + 1) * (float)crop_w / (float)dw;
            int ix0 = (int)floorf(fx0);
            int ix1 = (int)ceilf(fx1);
            if (ix1 <= ix0) ix1 = ix0 + 1;
            float r = 0.0f, g = 0.0f, b = 0.0f, wt = 0.0f;
            for (int sy = iy0; sy < iy1; ++sy) {
                float wy = (float)(sy + 1 < fy1 ? sy + 1 : fy1) - (float)(sy > fy0 ? sy : fy0);
                if (wy <= 0.0f) wy = 1.0f;
                int cy = sy0 + sy;
                if (cy < 0) cy = 0; else if (cy >= sh) cy = sh - 1;
                for (int sx = ix0; sx < ix1; ++sx) {
                    float wx = (float)(sx + 1 < fx1 ? sx + 1 : fx1) - (float)(sx > fx0 ? sx : fx0);
                    if (wx <= 0.0f) wx = 1.0f;
                    int cx = sx0 + sx;
                    if (cx < 0) cx = 0; else if (cx >= sw) cx = sw - 1;
                    float w = wx * wy;
                    const uint8_t *sp = src + ((size_t)cy * (size_t)sw + (size_t)cx) * 3u;
                    r += (float)sp[0] * w;
                    g += (float)sp[1] * w;
                    b += (float)sp[2] * w;
                    wt += w;
                }
            }
            uint8_t *dp = dst + ((size_t)y * (size_t)dw + (size_t)x) * 3u;
            float inv = wt > 0.0f ? 1.0f / wt : 1.0f;
            dp[0] = clamp_u8(r * inv);
            dp[1] = clamp_u8(g * inv);
            dp[2] = clamp_u8(b * inv);
        }
    }
}

void zc_ach_build_toast_bg_210x36(const uint8_t *bg_rgb, int bg_w, int bg_h, uint8_t *out_rgba) {
    const int W = 210, H = 36, B = 4;
    if (!bg_rgb || !out_rgba || bg_w < 640 || bg_h < 480) return;

    /* 1. Recessed dark mossy-slate interior from ach_screen_bg (76..278, 120..148) * 0.72 + vignette */
    memset(out_rgba, 0, (size_t)W * (size_t)H * 4u);
    for (int y = B; y < H - B; ++y) {
        float ny = ((float)y / (float)(H - 1)) * 2.0f - 1.0f;
        float ay = fabsf(ny);
        for (int x = B; x < W - B; ++x) {
            float nx = ((float)x / (float)(W - 1)) * 2.0f - 1.0f;
            float ax = fabsf(nx);
            float d = (ax > ay ? ax : ay) - 0.55f;
            if (d < 0.0f) d = 0.0f;
            if (d > 0.45f) d = 0.45f;
            float mult = 0.72f * (1.0f - (d / 0.45f) * 0.34f);
            const uint8_t *sp = bg_rgb + ((size_t)(120 + (y - B)) * (size_t)bg_w + (size_t)(76 + (x - B))) * 3u;
            uint8_t *dp = out_rgba + ((size_t)y * (size_t)W + (size_t)x) * 4u;
            dp[0] = clamp_u8((float)sp[0] * mult);
            dp[1] = clamp_u8((float)sp[1] * mult);
            dp[2] = clamp_u8((float)sp[2] * mult);
            dp[3] = 255u;
        }
    }

    /* 2. Downscaled Aztec fretwork strips (border thickness B=4 from retail 22px meander) */
    uint8_t t_tile[99 * 4 * 3], b_tile[99 * 4 * 3];
    resize_rgb_box_sample(bg_rgb, bg_w, bg_h, 48, 37, 544, 22, t_tile, 99, B);
    resize_rgb_box_sample(bg_rgb, bg_w, bg_h, 48, 458, 544, 22, b_tile, 99, B);
    for (int x = B; x < W - B; ++x) {
        int tx = (x - B) % 99;
        for (int y = 0; y < B; ++y) {
            const uint8_t *tp = t_tile + ((size_t)y * 99u + (size_t)tx) * 3u;
            const uint8_t *bp = b_tile + ((size_t)y * 99u + (size_t)tx) * 3u;
            uint8_t *dt = out_rgba + ((size_t)y * (size_t)W + (size_t)x) * 4u;
            uint8_t *db = out_rgba + ((size_t)(H - B + y) * (size_t)W + (size_t)x) * 4u;
            dt[0] = tp[0]; dt[1] = tp[1]; dt[2] = tp[2]; dt[3] = 255u;
            db[0] = bp[0]; db[1] = bp[1]; db[2] = bp[2]; db[3] = 255u;
        }
    }

    uint8_t l_tile[4 * 68 * 3], r_tile[4 * 68 * 3];
    resize_rgb_box_sample(bg_rgb, bg_w, bg_h, 0, 72, 22, 372, l_tile, B, 68);
    resize_rgb_box_sample(bg_rgb, bg_w, bg_h, 618, 72, 22, 372, r_tile, B, 68);
    for (int y = B; y < H - B; ++y) {
        int ty = (y - B) % 68;
        for (int x = 0; x < B; ++x) {
            const uint8_t *lp = l_tile + ((size_t)ty * (size_t)B + (size_t)x) * 3u;
            const uint8_t *rp = r_tile + ((size_t)ty * (size_t)B + (size_t)x) * 3u;
            uint8_t *dl = out_rgba + ((size_t)y * (size_t)W + (size_t)x) * 4u;
            uint8_t *dr = out_rgba + ((size_t)y * (size_t)W + (size_t)(W - B + x)) * 4u;
            dl[0] = lp[0]; dl[1] = lp[1]; dl[2] = lp[2]; dl[3] = 255u;
            dr[0] = rp[0]; dr[1] = rp[1]; dr[2] = rp[2]; dr[3] = 255u;
        }
    }

    /* 3. Four 6x6 carved corners */
    const int cs = B + 2;
    uint8_t corner[6 * 6 * 3];
    struct { int sx, sy, dx, dy; } cs_tab[4] = {
        {   0,  37,      0,      0 },
        { 616,  37, W - cs,      0 },
        {   0, 456,      0, H - cs },
        { 616, 456, W - cs, H - cs }
    };
    for (int ci = 0; ci < 4; ++ci) {
        resize_rgb_box_sample(bg_rgb, bg_w, bg_h, cs_tab[ci].sx, cs_tab[ci].sy, 24, 24, corner, cs, cs);
        for (int y = 0; y < cs; ++y) {
            for (int x = 0; x < cs; ++x) {
                const uint8_t *sp = corner + ((size_t)y * (size_t)cs + (size_t)x) * 3u;
                uint8_t *dp = out_rgba + ((size_t)(cs_tab[ci].dy + y) * (size_t)W + (size_t)(cs_tab[ci].dx + x)) * 4u;
                dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = 255u;
            }
        }
    }

    /* 4. Crisp outer (22,18,8) and inner (18,16,8) bevel strokes + subtle 2px rounded corner alpha */
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            uint8_t *dp = out_rgba + ((size_t)y * (size_t)W + (size_t)x) * 4u;
            int on_outer = (x == 0 || x == W - 1 || y == 0 || y == H - 1);
            int on_inner = (((x == B - 1 || x == W - B) && y >= B - 1 && y <= H - B) ||
                            ((y == B - 1 || y == H - B) && x >= B - 1 && x <= W - B));
            if (on_outer) {
                float a = 240.0f / 255.0f;
                dp[0] = clamp_u8(dp[0] * (1.0f - a) + 22.0f * a);
                dp[1] = clamp_u8(dp[1] * (1.0f - a) + 18.0f * a);
                dp[2] = clamp_u8(dp[2] * (1.0f - a) +  8.0f * a);
            } else if (on_inner) {
                float a = 220.0f / 255.0f;
                dp[0] = clamp_u8(dp[0] * (1.0f - a) + 18.0f * a);
                dp[1] = clamp_u8(dp[1] * (1.0f - a) + 16.0f * a);
                dp[2] = clamp_u8(dp[2] * (1.0f - a) +  8.0f * a);
            }
            /* Clip exact 4 outer corner pixels for soft rounded silhouette */
            if ((x == 0 && (y == 0 || y == H - 1)) || (x == W - 1 && (y == 0 || y == H - 1))) {
                dp[3] = 0u;
            } else {
                dp[3] = 255u;
            }
        }
    }
}

bool zc_ach_synthesize_all_assets(const ZcAchIoCallbacks *io, ZcAchLogFn logger) {
    if (!io || !io->load_rgb || !io->load_gray || !io->save_jpg || !io->save_png) return false;

    /* 1. Inflate compact SoA recipe stream */
    size_t raw_len_sz = (size_t)ZC_ACH_RECIPES_RAW_SIZE;
    uint8_t *raw = (uint8_t *)malloc(raw_len_sz);
    if (!raw) return false;
#ifdef ZC_ACH_USE_TINY_INFLATE
    int zrc = zc_zlib_uncompress(raw, &raw_len_sz, k_zc_ach_recipes_zlib, (size_t)ZC_ACH_RECIPES_ZLIB_SIZE);
    if (zrc != ZCT_OK || raw_len_sz != (size_t)ZC_ACH_RECIPES_RAW_SIZE) {
#else
    uLongf raw_len = (uLongf)raw_len_sz;
    int zrc = uncompress(raw, &raw_len, k_zc_ach_recipes_zlib, (uLong)ZC_ACH_RECIPES_ZLIB_SIZE);
    if (zrc != Z_OK || raw_len != (uLongf)ZC_ACH_RECIPES_RAW_SIZE) {
#endif
        free(raw);
        if (logger) logger("  [ERROR] Failed to decompress Achievement procedural recipes.");
        return false;
    }
    size_t raw_len_final = (size_t)ZC_ACH_RECIPES_RAW_SIZE;

    uint16_t rew_btn_w  = rd_u16(raw + 12);
    uint16_t card_btn_w = rd_u16(raw + 14);
    if (rew_btn_w < 90 || rew_btn_w > 600) rew_btn_w = 279;
    if (card_btn_w < 90 || card_btn_w > 600) card_btn_w = 312;

    RecipeSection *secs = NULL;
    int n_secs = 0;
    if (!parse_sections(raw, raw_len_final, &secs, &n_secs)) {
        free(raw);
        if (logger) logger("  [ERROR] Corrupt Achievement recipe stream header.");
        return false;
    }

    /* 2. Load 32 retail RGB donors + 20 retail alpha mask donors */
    AchRgbDonor rgb_don[ZC_ACH_TOTAL_RGB_DONORS];
    AchAlphaDonor alp_don[ZC_ACH_ALPHA_DONOR_COUNT];
    memset(rgb_don, 0, sizeof(rgb_don));
    memset(alp_don, 0, sizeof(alp_don));

    bool ok_all = true;
    for (int i = 0; i < ZC_ACH_RGB_DONOR_COUNT; ++i) {
        ZcProcBuf buf = { 0, 0, NULL };
        if (io->load_rgb(io->ctx, k_rgb_donor_paths[i], &buf) && buf.data) {
            rgb_don[i].w = buf.w; rgb_don[i].h = buf.h; rgb_don[i].rgb = buf.data;
        } else {
            ok_all = false;
            if (logger) {
                char msg[256];
                snprintf(msg, sizeof(msg), "  [WARN] Missing retail RGB donor: %s", k_rgb_donor_paths[i]);
                logger(msg);
            }
        }
    }
    for (int i = 0; i < ZC_ACH_ALPHA_DONOR_COUNT; ++i) {
        ZcProcBuf buf = { 0, 0, NULL };
        if (io->load_gray(io->ctx, k_alpha_donor_paths[i], &buf) && buf.data) {
            alp_don[i].w = buf.w; alp_don[i].h = buf.h; alp_don[i].gray = buf.data;
        } else {
            ok_all = false;
            if (logger) {
                char msg[256];
                snprintf(msg, sizeof(msg), "  [WARN] Missing retail alpha donor: %s", k_alpha_donor_paths[i]);
                logger(msg);
            }
        }
    }
    if (!ok_all) {
        for (int i = 0; i < ZC_ACH_TOTAL_RGB_DONORS; ++i) free(rgb_don[i].rgb);
        for (int i = 0; i < ZC_ACH_ALPHA_DONOR_COUNT; ++i) free(alp_don[i].gray);
        free(secs); free(raw);
        return false;
    }

    /* Generate 24 deterministic V3-recolored retail button donors (indices 33..56) */
    for (int bi = 0; bi < 8; ++bi) {
        const AchRgbDonor *src = &rgb_don[k_v3_btn_specs[bi].rgb_id];
        int cw = k_v3_btn_specs[bi].cel_w;
        for (int si = 0; si < 3; ++si) {
            int x0 = si * cw;
            int sw = (x0 + cw <= src->w) ? cw : (src->w - x0);
            if (sw <= 0) continue;
            int did = ZC_ACH_RGB_DONOR_COUNT + bi * 3 + si;
            rgb_don[did].w = sw;
            rgb_don[did].h = src->h;
            rgb_don[did].rgb = (uint8_t *)malloc((size_t)sw * (size_t)src->h * 3u);
            if (rgb_don[did].rgb) {
                recolor_v3_rgb_u8(src->rgb, src->w, x0, sw, src->h, si, rgb_don[did].rgb);
            }
        }
    }

    int written = 0;
    size_t cons = 0;

    /* 3. ach_screen_bg.jpg + ach_rewards_bg.jpg + ach_content_mask.png + ach_border_overlay.png */
    {
        const int W = 640, H = 480;
        const size_t np = (size_t)W * (size_t)H;
        float *ach_f = (float *)calloc(np * 3u, sizeof(float));
        uint8_t *ach_u8 = (uint8_t *)malloc(np * 3u);
        uint8_t *rew_u8 = (uint8_t *)malloc(np * 3u);
        uint8_t *mask_u8 = (uint8_t *)malloc(np);
        uint8_t *mask_rgba = (uint8_t *)malloc(np * 4u);
        uint8_t *ov_rgba = (uint8_t *)malloc(np * 4u);
        if (ach_f && ach_u8 && rew_u8 && mask_u8 && mask_rgba && ov_rgba) {
            for (int sub = 0; sub < 4; ++sub) {
                const RecipeSection *s = find_sec(secs, n_secs, TGT_ACH_BG, 0, (uint16_t)sub);
                if (s) apply_rgb_pass(ach_f, W, H, rgb_don, ZC_ACH_TOTAL_RGB_DONORS, s->ps, s->mode_or_blend, s->flags, s->op_count, s->payload, s->payload_len, &cons);
            }
            for (size_t i = 0; i < np * 3u; ++i) ach_u8[i] = clamp_u8(ach_f[i]);
            if (io->save_jpg(io->ctx, "ach_screen_bg.jpg", W, H, ach_u8, 95)) written++;

            {
                uint8_t *toast_rgba = (uint8_t *)malloc(210u * 36u * 4u);
                if (toast_rgba) {
                    zc_ach_build_toast_bg_210x36(ach_u8, W, H, toast_rgba);
                    if (io->save_png(io->ctx, "ach_toast_bg.png", 210, 36, toast_rgba)) written++;
                    free(toast_rgba);
                }
            }

            /* Consolidated: only ach_screen_bg.jpg is emitted (masking & rewards reuse it directly). */
        }
        free(ach_f); free(ach_u8); free(rew_u8); free(mask_u8); free(mask_rgba); free(ov_rgba);
    }

    /* 4. ach_btn_back_3state.png (exact 0 KB recipe from GauntBackButton + V3 LUT) */
    {
        const int cw = 93, ch = 33, W = 279;
        uint8_t *back_rgba = (uint8_t *)calloc((size_t)W * (size_t)ch * 4u, 1);
        if (back_rgba && rgb_don[10].rgb && alp_don[0].gray && rgb_don[10].w >= W && alp_don[0].w >= W) {
            for (int si = 0; si < 3; ++si) {
                uint8_t *cel_rgb = rgb_don[ZC_ACH_RGB_DONOR_COUNT + si].rgb; /* precomputed V3 GauntBackButton! */
                if (!cel_rgb) continue;
                for (int y = 0; y < ch; ++y) {
                    for (int x = 0; x < cw; ++x) {
                        uint8_t *p = back_rgba + ((size_t)y * (size_t)W + (size_t)(si * cw + x)) * 4u;
                        p[0] = cel_rgb[((size_t)y * (size_t)cw + (size_t)x) * 3u + 0];
                        p[1] = cel_rgb[((size_t)y * (size_t)cw + (size_t)x) * 3u + 1];
                        p[2] = cel_rgb[((size_t)y * (size_t)cw + (size_t)x) * 3u + 2];
                        p[3] = alp_don[0].gray[(size_t)y * (size_t)alp_don[0].w + (size_t)(si * cw + x)];
                    }
                }
            }
            if (io->save_png(io->ctx, "ach_btn_back_3state.png", W, ch, back_rgba)) written++;
        }
        free(back_rgba);
    }

    /* 5. ach_btn_rewards_3state.png & ach_btn_card_3state.png */
    {
        struct { uint8_t tgt; const char *name; int total_w; } btns[2] = {
            { TGT_BTN_REW,  "ach_btn_rewards_3state.png", (int)rew_btn_w },
            { TGT_BTN_CARD, "ach_btn_card_3state.png",    (int)card_btn_w }
        };
        for (int bi = 0; bi < 2; ++bi) {
            int W = btns[bi].total_w, cw = W / 3, ch = 33;
            size_t cnp = (size_t)cw * (size_t)ch;
            uint8_t *strip = (uint8_t *)calloc((size_t)W * (size_t)ch * 4u, 1);
            float *cf_rgb = (float *)calloc(cnp * 3u, sizeof(float));
            float *cf_a   = (float *)calloc(cnp, sizeof(float));
            uint8_t *gn_base = (uint8_t *)malloc(cnp);
            if (strip && cf_rgb && cf_a && gn_base) {
                for (int si = 0; si < 3; ++si) {
                    memset(cf_rgb, 0, cnp * 3u * sizeof(float));
                    memset(cf_a, 0, cnp * sizeof(float));
                    const RecipeSection *r4 = find_sec(secs, n_secs, btns[bi].tgt, 0, (uint16_t)(si * 2 + 0));
                    const RecipeSection *r2 = find_sec(secs, n_secs, btns[bi].tgt, 0, (uint16_t)(si * 2 + 1));
                    if (r4) apply_rgb_pass(cf_rgb, cw, ch, rgb_don, ZC_ACH_TOTAL_RGB_DONORS, r4->ps, r4->mode_or_blend, r4->flags, r4->op_count, r4->payload, r4->payload_len, &cons);
                    if (r2) apply_rgb_pass(cf_rgb, cw, ch, rgb_don, ZC_ACH_TOTAL_RGB_DONORS, r2->ps, r2->mode_or_blend, r2->flags, r2->op_count, r2->payload, r2->payload_len, &cons);

                    const RecipeSection *a4 = find_sec(secs, n_secs, btns[bi].tgt, 1, (uint16_t)(si * 2 + 0));
                    const RecipeSection *a2 = find_sec(secs, n_secs, btns[bi].tgt, 1, (uint16_t)(si * 2 + 1));
                    if (a4) apply_alpha_pass(cf_a, cw, ch, alp_don, ZC_ACH_ALPHA_DONOR_COUNT, a4->ps, a4->step, a4->mode_or_blend, a4->flags, a4->op_count, a4->payload, a4->payload_len, &cons);
                    if (alp_don[1].gray) {
                        resize_gray_bilinear(alp_don[1].gray, alp_don[1].w, alp_don[1].h, si * 94, 94, gn_base, cw, ch);
                        for (size_t i = 0; i < cnp; ++i) {
                            if (fabsf((float)gn_base[i] - cf_a[i]) <= 2.0f) cf_a[i] = (float)gn_base[i];
                        }
                    }
                    if (a2) apply_alpha_pass(cf_a, cw, ch, alp_don, ZC_ACH_ALPHA_DONOR_COUNT, a2->ps, a2->step, a2->mode_or_blend, a2->flags, a2->op_count, a2->payload, a2->payload_len, &cons);

                    for (int y = 0; y < ch; ++y) {
                        for (int x = 0; x < cw; ++x) {
                            size_t si_px = (size_t)y * (size_t)cw + (size_t)x;
                            uint8_t *p = strip + ((size_t)y * (size_t)W + (size_t)(si * cw + x)) * 4u;
                            p[0] = clamp_u8(cf_rgb[si_px * 3u + 0]);
                            p[1] = clamp_u8(cf_rgb[si_px * 3u + 1]);
                            p[2] = clamp_u8(cf_rgb[si_px * 3u + 2]);
                            p[3] = clamp_u8(cf_a[si_px]);
                        }
                    }
                }
                if (io->save_png(io->ctx, btns[bi].name, W, ch, strip)) written++;
            }
            free(strip); free(cf_rgb); free(cf_a); free(gn_base);
        }
    }

    /* 6. ach_mm_trophies_6x3_sheet.png (768x576 RGBA) */
    {
        const int CW = 128, CH = 192, SW = CW * 6, SH = CH * 3;
        const size_t cnp = (size_t)CW * (size_t)CH;
        uint8_t *sheet = (uint8_t *)calloc((size_t)SW * (size_t)SH * 4u, 1);
        float *n_rgb = (float *)malloc(cnp * 3u * sizeof(float));
        float *n_a   = (float *)malloc(cnp * sizeof(float));
        float *s_rgb = (float *)malloc(cnp * 3u * sizeof(float));
        float *s_a   = (float *)malloc(cnp * sizeof(float));
        float *syn_a = (float *)malloc(cnp * sizeof(float));
        if (sheet && n_rgb && n_a && s_rgb && s_a && syn_a) {
            for (int ti = 0; ti < 6; ++ti) {
                for (size_t i = 0; i < cnp; ++i) {
                    n_rgb[i * 3u + 0] = 28.0f; n_rgb[i * 3u + 1] = 30.0f; n_rgb[i * 3u + 2] = 26.0f;
                    n_a[i] = 0.0f;
                }
                for (int p = 0; p < 3; ++p) {
                    const RecipeSection *rs = find_sec(secs, n_secs, TGT_TROPHIES, 0, (uint16_t)(ti * 3 + p));
                    if (rs) apply_rgb_pass(n_rgb, CW, CH, rgb_don, ZC_ACH_TOTAL_RGB_DONORS, rs->ps, rs->mode_or_blend, rs->flags, rs->op_count, rs->payload, rs->payload_len, &cons);
                }
                for (int p = 0; p < 2; ++p) {
                    const RecipeSection *as = find_sec(secs, n_secs, TGT_TROPHIES, 1, (uint16_t)(ti * 2 + p));
                    if (as) apply_alpha_pass(n_a, CW, CH, alp_don, ZC_ACH_ALPHA_DONOR_COUNT, as->ps, as->step, as->mode_or_blend, as->flags, as->op_count, as->payload, as->payload_len, &cons);
                }
                for (int y = 0; y < CH; ++y) {
                    for (int x = 0; x < CW; ++x) {
                        size_t i = (size_t)y * (size_t)CW + (size_t)x;
                        uint8_t *p = sheet + ((size_t)y * (size_t)SW + (size_t)(ti * CW + x)) * 4u;
                        p[0] = clamp_u8(n_rgb[i * 3u + 0]); p[1] = clamp_u8(n_rgb[i * 3u + 1]);
                        p[2] = clamp_u8(n_rgb[i * 3u + 2]); p[3] = clamp_u8(n_a[i]);
                    }
                }
                unify_trophy_grass_row0(sheet, ti, CW, CH, SW);
                for (int y = 0; y < CH; ++y) {
                    for (int x = 0; x < CW; ++x) {
                        size_t i = (size_t)y * (size_t)CW + (size_t)x;
                        const uint8_t *p = sheet + ((size_t)y * (size_t)SW + (size_t)(ti * CW + x)) * 4u;
                        n_rgb[i * 3u + 0] = (float)p[0]; n_rgb[i * 3u + 1] = (float)p[1];
                        n_rgb[i * 3u + 2] = (float)p[2]; n_a[i] = (float)p[3];
                    }
                }
                for (int si = 1; si <= 2; ++si) {
                    derive_trophy_state(n_rgb, n_a, ti, si == 2, s_rgb, s_a);
                    for (int y = 0; y < CH; ++y) {
                        for (int x = 0; x < CW; ++x) {
                            size_t i = (size_t)y * (size_t)CW + (size_t)x;
                            uint8_t *p = sheet + ((size_t)(si * CH + y) * (size_t)SW + (size_t)(ti * CW + x)) * 4u;
                            p[0] = clamp_u8(s_rgb[i * 3u + 0]); p[1] = clamp_u8(s_rgb[i * 3u + 1]);
                            p[2] = clamp_u8(s_rgb[i * 3u + 2]); p[3] = clamp_u8(s_a[i]);
                        }
                    }
                }
            }
            if (io->save_png(io->ctx, "ach_mm_trophies_6x3_sheet.png", SW, SH, sheet)) written++;
        }
        free(sheet); free(n_rgb); free(n_a); free(s_rgb); free(s_a); free(syn_a);
    }

    /* 7. ach_icons_atlas_40.png & ach_icons_atlas_locked_40.png (320x240 RGBA) */
    {
        const int W = 320, H = 240;
        const size_t np = (size_t)W * (size_t)H;
        float *ic_f = (float *)calloc(np * 3u, sizeof(float));
        uint8_t *ic_rgba = (uint8_t *)malloc(np * 4u);
        uint8_t *lock_rgba = (uint8_t *)malloc(np * 4u);
        if (ic_f && ic_rgba && lock_rgba) {
            for (int sub = 0; sub < 2; ++sub) {
                const RecipeSection *s = find_sec(secs, n_secs, TGT_ICONS_40, 0, (uint16_t)sub);
                if (s) apply_rgb_pass(ic_f, W, H, rgb_don, ZC_ACH_TOTAL_RGB_DONORS, s->ps, s->mode_or_blend, s->flags, s->op_count, s->payload, s->payload_len, &cons);
            }
            /* Deterministic 40x40 rounded-corner tile alpha (matching 128x128 r=14 downsampled) */
            for (int y = 0; y < H; ++y) {
                int ly = y % 40;
                for (int x = 0; x < W; ++x) {
                    int lx = x % 40;
                    float d = sdf_rounded_box((float)lx + 0.5f, (float)ly + 0.5f, 0.0f, 0.0f, 40.0f, 40.0f, 4.375f);
                    float a = clamp_f(0.5f - d, 0.0f, 1.0f);
                    size_t i = (size_t)y * (size_t)W + (size_t)x;
                    ic_rgba[i * 4u + 0] = clamp_u8(ic_f[i * 3u + 0]);
                    ic_rgba[i * 4u + 1] = clamp_u8(ic_f[i * 3u + 1]);
                    ic_rgba[i * 4u + 2] = clamp_u8(ic_f[i * 3u + 2]);
                    ic_rgba[i * 4u + 3] = clamp_u8(a * 255.0f);
                }
            }
            if (io->save_png(io->ctx, "ach_icons_atlas_40.png", W, H, ic_rgba)) written++;
            zc_ach_build_locked_atlas(ic_rgba, W, H, lock_rgba);
            if (io->save_png(io->ctx, "ach_icons_atlas_locked_40.png", W, H, lock_rgba)) written++;
        }
        free(ic_f); free(ic_rgba); free(lock_rgba);
    }

    /* 8. ach_tile_frames_44.png & ach_tier_pips_8.png (0 KB recipe) */
    {
        uint8_t *fr = (uint8_t *)malloc(264u * 44u * 4u);
        uint8_t *pp = (uint8_t *)malloc(48u * 8u * 4u);
        if (fr) {
            zc_ach_build_tile_frames_44(fr);
            if (io->save_png(io->ctx, "ach_tile_frames_44.png", 264, 44, fr)) written++;
        }
        if (pp) {
            zc_ach_build_tier_pips_8(pp);
            if (io->save_png(io->ctx, "ach_tier_pips_8.png", 48, 8, pp)) written++;
        }
        free(fr); free(pp);
    }

    for (int i = 0; i < ZC_ACH_TOTAL_RGB_DONORS; ++i) free(rgb_don[i].rgb);
    for (int i = 0; i < ZC_ACH_ALPHA_DONOR_COUNT; ++i) free(alp_don[i].gray);
    free(secs);
    free(raw);

    if (logger) {
        char buf[160];
        snprintf(buf, sizeof(buf), "  [OK] Procedurally synthesized %d/13 Achievement & Trophies pure-retail assets in images\\", written);
        logger(buf);
    }
    return (written == 13);
}

/* =========================================================================
 * Heap-allocated On-Demand Session API (used by zumaachievement.dll)
 * ========================================================================= */

struct ZcAchSession {
    ZcAchIoCallbacks io;
    ZcAchLogFn       logger;
    uint8_t         *raw;
    size_t           raw_len;
    RecipeSection   *secs;
    int              n_secs;
    uint16_t         rew_btn_w;
    uint16_t         card_btn_w;

    AchRgbDonor      rgb_don[ZC_ACH_TOTAL_RGB_DONORS];
    AchAlphaDonor    alp_don[ZC_ACH_ALPHA_DONOR_COUNT];

    /* Cached optional frog donors loaded lazily */
    int              extra_loaded;
    AchRgbDonor      tongue_rgb;
    AchAlphaDonor    tongue_alp;
    AchRgbDonor      eyeblink_rgb;
    AchAlphaDonor    hatchback_alp;

    /* Cached shared intermediates */
    float           *ach_bg_f;     /* 640x480x3 float */
    uint8_t         *ach_bg_u8;    /* 640x480x3 u8 */
    uint8_t         *ach_mask_u8;  /* 640x480 u8 */
    uint8_t         *ach_ov_rgba;  /* 640x480x4 u8 */
    uint8_t         *icons_rgba;   /* 320x240x4 u8 */
    uint8_t         *rew_ic_rgba;  /* 240x160x4 u8 */
    uint8_t         *frog_strip;   /* 540x108x3 u8 (5 skins side-by-side) */
    int              frog_strip_ok;
};

static uint8_t *dup_buf(const uint8_t *src, size_t nbytes)
{
    uint8_t *dst = (uint8_t *)malloc(nbytes);
    if (dst) memcpy(dst, src, nbytes);
    return dst;
}

static bool sess_ensure_ach_bg(ZcAchSession *s)
{
    if (s->ach_bg_u8 && s->ach_bg_f) return true;
    const int W = 640, H = 480;
    const size_t np = (size_t)W * (size_t)H;
    float *ach_f = (float *)calloc(np * 3u, sizeof(float));
    uint8_t *ach_u8 = (uint8_t *)malloc(np * 3u);
    if (!ach_f || !ach_u8) { free(ach_f); free(ach_u8); return false; }
    size_t cons = 0;
    for (int sub = 0; sub < 4; ++sub) {
        const RecipeSection *sec = find_sec(s->secs, s->n_secs, TGT_ACH_BG, 0, (uint16_t)sub);
        if (sec) apply_rgb_pass(ach_f, W, H, s->rgb_don, ZC_ACH_TOTAL_RGB_DONORS,
                                sec->ps, sec->mode_or_blend, sec->flags, sec->op_count,
                                sec->payload, sec->payload_len, &cons);
    }
    for (size_t i = 0; i < np * 3u; ++i) ach_u8[i] = clamp_u8(ach_f[i]);
    s->ach_bg_f = ach_f;
    s->ach_bg_u8 = ach_u8;
    return true;
}

static bool sess_ensure_mask_ov(ZcAchSession *s)
{
    if (s->ach_mask_u8 && s->ach_ov_rgba) return true;
    if (!sess_ensure_ach_bg(s)) return false;
    const int W = 640, H = 480;
    const size_t np = (size_t)W * (size_t)H;
    uint8_t *mask = (uint8_t *)malloc(np);
    uint8_t *ov   = (uint8_t *)malloc(np * 4u);
    if (!mask || !ov) { free(mask); free(ov); return false; }
    if (!zc_ach_build_interior_mask(s->ach_bg_u8, W, H, mask, ov)) {
        free(mask); free(ov); return false;
    }
    s->ach_mask_u8 = mask;
    s->ach_ov_rgba = ov;
    return true;
}

static bool sess_ensure_icons_atlas(ZcAchSession *s, int is_rew)
{
    uint8_t **slot = is_rew ? &s->rew_ic_rgba : &s->icons_rgba;
    if (*slot) return true;
    const int W = is_rew ? 240 : 320;
    const int H = is_rew ? 160 : 240;
    const uint8_t tgt = is_rew ? TGT_REW_ICONS_40 : TGT_ICONS_40;
    const size_t np = (size_t)W * (size_t)H;
    float *ic_f = (float *)calloc(np * 3u, sizeof(float));
    uint8_t *ic_rgba = (uint8_t *)malloc(np * 4u);
    if (!ic_f || !ic_rgba) { free(ic_f); free(ic_rgba); return false; }
    size_t cons = 0;
    int found = 0;
    for (int sub = 0; sub < 2; ++sub) {
        const RecipeSection *sec = find_sec(s->secs, s->n_secs, tgt, 0, (uint16_t)sub);
        if (sec) {
            found = 1;
            apply_rgb_pass(ic_f, W, H, s->rgb_don, ZC_ACH_TOTAL_RGB_DONORS,
                           sec->ps, sec->mode_or_blend, sec->flags, sec->op_count,
                           sec->payload, sec->payload_len, &cons);
        }
    }
    if (!found) { free(ic_f); free(ic_rgba); return false; }
    for (int y = 0; y < H; ++y) {
        int ly = y % 40;
        for (int x = 0; x < W; ++x) {
            int lx = x % 40;
            float d = sdf_rounded_box((float)lx + 0.5f, (float)ly + 0.5f, 0.0f, 0.0f, 40.0f, 40.0f, 4.375f);
            float a = clamp_f(0.5f - d, 0.0f, 1.0f);
            size_t i = (size_t)y * (size_t)W + (size_t)x;
            ic_rgba[i * 4u + 0] = clamp_u8(ic_f[i * 3u + 0]);
            ic_rgba[i * 4u + 1] = clamp_u8(ic_f[i * 3u + 1]);
            ic_rgba[i * 4u + 2] = clamp_u8(ic_f[i * 3u + 2]);
            ic_rgba[i * 4u + 3] = clamp_u8(a * 255.0f);
        }
    }
    free(ic_f);
    *slot = ic_rgba;
    return true;
}

static void sess_ensure_extra_frog_donors(ZcAchSession *s)
{
    if (s->extra_loaded) return;
    s->extra_loaded = 1;
    ZcProcBuf b = { 0, 0, NULL };
    if (s->io.load_rgb(s->io.ctx, "images/Tongue.gif", &b) && b.data) {
        s->tongue_rgb.w = b.w; s->tongue_rgb.h = b.h; s->tongue_rgb.rgb = b.data;
    }
    b.data = NULL; b.w = b.h = 0;
    if (s->io.load_gray(s->io.ctx, "images/_Tongue.gif", &b) && b.data) {
        s->tongue_alp.w = b.w; s->tongue_alp.h = b.h; s->tongue_alp.gray = b.data;
    }
    b.data = NULL; b.w = b.h = 0;
    if (s->io.load_rgb(s->io.ctx, "images/EYEBLINK.gif", &b) && b.data) {
        s->eyeblink_rgb.w = b.w; s->eyeblink_rgb.h = b.h; s->eyeblink_rgb.rgb = b.data;
    }
    b.data = NULL; b.w = b.h = 0;
    if (s->io.load_gray(s->io.ctx, "images/_hatchback.gif", &b) && b.data) {
        s->hatchback_alp.w = b.w; s->hatchback_alp.h = b.h; s->hatchback_alp.gray = b.data;
    }
}

static bool sess_ensure_frog_strip(ZcAchSession *s)
{
    if (s->frog_strip_ok) return (s->frog_strip != NULL);
    s->frog_strip_ok = 1;
    const int CW = 108, CH = 108, W = CW * 5;
    uint8_t *strip = (uint8_t *)calloc((size_t)W * (size_t)CH * 3u, 1);
    float *cf = (float *)calloc((size_t)CW * (size_t)CH * 3u, sizeof(float));
    if (!strip || !cf) { free(strip); free(cf); return false; }
    size_t cons = 0;
    int any = 0;
    for (int si = 0; si < 5; ++si) {
        memset(cf, 0, (size_t)CW * (size_t)CH * 3u * sizeof(float));
        const RecipeSection *r4 = find_sec(s->secs, s->n_secs, TGT_FROG_SKINS, 0, (uint16_t)(si * 2 + 0));
        const RecipeSection *r2 = find_sec(s->secs, s->n_secs, TGT_FROG_SKINS, 0, (uint16_t)(si * 2 + 1));
        if (!r4) continue;
        any = 1;
        apply_rgb_pass(cf, CW, CH, s->rgb_don, ZC_ACH_TOTAL_RGB_DONORS, r4->ps, r4->mode_or_blend, r4->flags, r4->op_count, r4->payload, r4->payload_len, &cons);
        if (r2) apply_rgb_pass(cf, CW, CH, s->rgb_don, ZC_ACH_TOTAL_RGB_DONORS, r2->ps, r2->mode_or_blend, r2->flags, r2->op_count, r2->payload, r2->payload_len, &cons);
        for (int y = 0; y < CH; ++y) {
            for (int x = 0; x < CW; ++x) {
                size_t sp = ((size_t)y * (size_t)CW + (size_t)x) * 3u;
                size_t dp = ((size_t)y * (size_t)W + (size_t)(si * CW + x)) * 3u;
                strip[dp + 0] = clamp_u8(cf[sp + 0]);
                strip[dp + 1] = clamp_u8(cf[sp + 1]);
                strip[dp + 2] = clamp_u8(cf[sp + 2]);
            }
        }
    }
    free(cf);
    if (!any) { free(strip); return false; }
    s->frog_strip = strip;
    return true;
}

typedef struct { float pos; uint8_t r, g, b; } FrogStop;

static void eval_frog_palette(const FrogStop *st, int n, float t, float *out_r, float *out_g, float *out_b)
{
    t = clamp_f(t, 0.0f, 1.0f);
    if (t <= st[0].pos) { *out_r = st[0].r / 255.0f; *out_g = st[0].g / 255.0f; *out_b = st[0].b / 255.0f; return; }
    for (int k = 0; k < n - 1; ++k) {
        if (t <= st[k + 1].pos) {
            float den = st[k + 1].pos - st[k].pos;
            float u = (den > 1e-6f) ? ((t - st[k].pos) / den) : 0.0f;
            *out_r = (st[k].r + (st[k + 1].r - st[k].r) * u) / 255.0f;
            *out_g = (st[k].g + (st[k + 1].g - st[k].g) * u) / 255.0f;
            *out_b = (st[k].b + (st[k + 1].b - st[k].b) * u) / 255.0f;
            return;
        }
    }
    *out_r = st[n - 1].r / 255.0f; *out_g = st[n - 1].g / 255.0f; *out_b = st[n - 1].b / 255.0f;
}

/* Exact port of build_tongue() from build_frog_skins_v5.py */
static uint8_t *build_frog_tongue_rgba(int skin_idx, const AchRgbDonor *t_rgb, const AchAlphaDonor *t_alp, int *out_w, int *out_h)
{
    if (!t_rgb->rgb || t_rgb->w <= 0 || t_rgb->h <= 0) return NULL;
    static const FrogStop k_rainbow[6] = {
        { 0.00f, 226,  76, 132 }, { 0.20f, 244, 182,  72 }, { 0.40f,  82, 214, 152 },
        { 0.60f,  66, 198, 240 }, { 0.80f,  96, 118, 232 }, { 1.00f, 182,  92, 226 }
    };
    static const FrogStop k_pals[4][5] = {
        { {0.00f,8,30,20}, {0.32f,22,104,68}, {0.64f,70,188,128}, {0.88f,172,236,190}, {1.00f,226,224,168} },
        { {0.00f,14,10,10}, {0.34f,48,38,34}, {0.68f,108,72,54}, {0.90f,206,98,38}, {1.00f,248,192,102} },
        { {0.00f,44,20,6}, {0.30f,150,74,14}, {0.60f,238,164,34}, {0.84f,255,222,108}, {1.00f,255,250,198} },
        { {0.00f,18,12,40}, {0.34f,66,42,122}, {0.66f,128,86,192}, {0.88f,108,202,236}, {1.00f,232,240,252} }
    };
    int W = t_rgb->w, H = t_rgb->h;
    uint8_t *out = (uint8_t *)calloc((size_t)W * (size_t)H * 4u, 1);
    if (!out) return NULL;
    for (int y = 0; y < H; ++y) {
        float v = (H > 1) ? ((float)y / (float)(H - 1)) : 0.0f;
        for (int x = 0; x < W; ++x) {
            float u = (W > 1) ? ((float)x / (float)(W - 1)) : 0.0f;
            float center = 1.0f - fabsf(u - 0.5f) * 2.0f;
            size_t pi = ((size_t)y * (size_t)W + (size_t)x);
            float lum = (0.299f * t_rgb->rgb[pi * 3u + 0] + 0.587f * t_rgb->rgb[pi * 3u + 1] + 0.114f * t_rgb->rgb[pi * 3u + 2]) / 255.0f;
            uint8_t a = 255u;
            if (t_alp->gray && t_alp->w == W && t_alp->h == H) a = t_alp->gray[pi];
            float r, g, b;
            if (skin_idx == 4) {
                float t_rb = clamp_f(0.08f + u * 0.72f + v * 0.22f, 0.0f, 1.0f);
                eval_frog_palette(k_rainbow, 6, t_rb, &r, &g, &b);
                float mul = clamp_f(lum * 1.46f + 0.14f, 0.18f, 1.08f);
                r = clamp_f(r * mul, 0.0f, 1.0f); g = clamp_f(g * mul, 0.0f, 1.0f); b = clamp_f(b * mul, 0.0f, 1.0f);
                float hi = clamp_f((lum - 0.50f) / 0.30f, 0.0f, 1.0f) * 0.34f;
                r += (1.0f - r) * hi; g += (1.0f - g) * hi; b += (1.0f - b) * hi;
                if (lum < 0.14f) { r *= 0.55f; g *= 0.55f; b *= 0.55f; }
            } else {
                float t = clamp_f((lum - 0.08f) / 0.62f, 0.0f, 1.0f);
                eval_frog_palette(k_pals[skin_idx], 5, t, &r, &g, &b);
                if (skin_idx == 2 && center > 0.25f) {
                    float tip = clamp_f((v - 0.72f) / 0.24f, 0.0f, 1.0f) * 0.30f;
                    r = r * (1.0f - tip) + 0.16f * tip;
                    g = g * (1.0f - tip) + 0.78f * tip;
                    b = b * (1.0f - tip) + 0.72f * tip;
                } else if (skin_idx == 1) {
                    float crk = clamp_f((center - 0.74f) / 0.26f, 0.0f, 1.0f) * clamp_f((v - 0.48f) / 0.48f, 0.0f, 1.0f) * 0.30f;
                    r = clamp_f(r + 0.92f * crk, 0.0f, 1.0f);
                    g = clamp_f(g + 0.34f * crk, 0.0f, 1.0f);
                    b = clamp_f(b + 0.06f * crk, 0.0f, 1.0f);
                } else if (skin_idx == 3 && v > 0.32f) {
                    float neb = clamp_f(sinf(u * 4.5f + v * 3.0f) * 0.5f + 0.5f, 0.0f, 1.0f) * 0.20f;
                    r = clamp_f(r + 0.28f * neb, 0.0f, 1.0f);
                    g = clamp_f(g + 0.72f * neb, 0.0f, 1.0f);
                    b = clamp_f(b + 0.96f * neb, 0.0f, 1.0f);
                    uint32_t h = ((uint32_t)x * 73856093u) ^ ((uint32_t)y * 19349663u) ^ 0x9E3779B9u;
                    if (a > 128u && (h % 37u) == 0u) { r = 0.94f; g = 0.97f; b = 1.0f; }
                }
            }
            out[pi * 4u + 0] = clamp_u8(r * 255.0f);
            out[pi * 4u + 1] = clamp_u8(g * 255.0f);
            out[pi * 4u + 2] = clamp_u8(b * 255.0f);
            out[pi * 4u + 3] = a;
        }
    }
    *out_w = W; *out_h = H;
    return out;
}

static int cmp_f32(const void *a, const void *b)
{
    float fa = *(const float *)a, fb = *(const float *)b;
    return (fa > fb) - (fa < fb);
}

/* Exact port of build_eyeblink() from build_frog_skins_v5.py */
static uint8_t *build_frog_eyeblink_rgba(int skin_idx, const AchRgbDonor *eb, const AchRgbDonor *sf,
                                         const uint8_t *body_rgb_108, int *out_w, int *out_h)
{
    if (!eb->rgb || eb->w != 58 || eb->h != 40 || !sf->rgb || sf->w < 83 || sf->h < 62) return NULL;
    static const FrogStop k_lids[4][5] = {
        { {0.00f,8,28,20}, {0.28f,24,62,42}, {0.55f,48,112,70}, {0.80f,86,162,116}, {1.00f,132,198,152} },
        { {0.00f,9,10,12}, {0.28f,32,28,27}, {0.56f,54,51,48}, {0.82f,80,76,72}, {1.00f,104,100,96} },
        { {0.00f,36,19,6}, {0.28f,100,58,14}, {0.56f,172,118,30}, {0.82f,224,174,64}, {1.00f,246,214,116} },
        { {0.00f,14,16,30}, {0.28f,32,38,68}, {0.56f,58,62,104}, {0.82f,88,86,138}, {1.00f,124,110,170} }
    };
    const int W = 58, H = 40;
    uint8_t *out = (uint8_t *)calloc((size_t)W * (size_t)H * 4u, 1);
    float *a = (float *)calloc(20u * 58u, sizeof(float));
    int *strong = (int *)calloc(20u * 58u, sizeof(int));
    uint8_t *fill_m = (uint8_t *)calloc(20u * 58u, 1);
    float (*brow_med)[3] = (float (*)[3])calloc(58u, sizeof(*brow_med));
    float (*col_hue)[3] = (float (*)[3])calloc(58u, sizeof(*col_hue));
    float *col_lum = (float *)calloc(58u, sizeof(float));
    if (!out || !a || !strong || !fill_m || !brow_med || !col_hue || !col_lum) {
        free(out); free(a); free(strong); free(fill_m); free(brow_med); free(col_hue); free(col_lum);
        return NULL;
    }

    if (skin_idx == 4 && body_rgb_108) {
        for (int x = 0; x < 58; ++x) {
            for (int c = 0; c < 3; ++c) {
                float vals[8];
                for (int dy = 0; dy < 8; ++dy) {
                    vals[dy] = (float)body_rgb_108[((size_t)(34 + dy) * 108u + (size_t)(25 + x)) * 3u + c] / 255.0f;
                }
                qsort(vals, 8, sizeof(float), cmp_f32);
                brow_med[x][c] = 0.5f * (vals[3] + vals[4]);
            }
        }
        for (int x = 0; x < 58; ++x) {
            int x0 = (x > 2) ? (x - 2) : 0;
            int x1 = (x + 3 < 58) ? (x + 3) : 58;
            float cnt = (float)(x1 - x0);
            for (int c = 0; c < 3; ++c) {
                float sm = 0.0f;
                for (int k = x0; k < x1; ++k) sm += brow_med[k][c];
                col_hue[x][c] = sm / cnt;
            }
            float l = 0.299f * col_hue[x][0] + 0.587f * col_hue[x][1] + 0.114f * col_hue[x][2];
            col_lum[x] = (l > 0.25f) ? l : 0.25f;
        }
    }

    for (int fi = 0; fi < 2; ++fi) {
        for (int y = 0; y < 20; ++y) {
            for (int x = 0; x < 58; ++x) {
                size_t ei = ((size_t)(fi * 20 + y) * 58u + (size_t)x) * 3u;
                size_t si = ((size_t)(42 + y) * (size_t)sf->w + (size_t)(25 + x)) * 3u;
                float dr = ((float)eb->rgb[ei + 0] - (float)sf->rgb[si + 0]) / 255.0f;
                float dg = ((float)eb->rgb[ei + 1] - (float)sf->rgb[si + 1]) / 255.0f;
                float db = ((float)eb->rgb[ei + 2] - (float)sf->rgb[si + 2]) / 255.0f;
                float diff = sqrtf(dr * dr + dg * dg + db * db);
                float av = clamp_f((diff - 0.045f) / 0.115f, 0.0f, 1.0f);
                if (x >= 23 && x < 35) av = 0.0f;
                if (x == 0 || x == 57) av = 0.0f;
                a[y * 58 + x] = av;
                strong[y * 58 + x] = (av > 0.35f) ? 1 : 0;
            }
        }
        for (int y = 0; y < 20; ++y) {
            for (int x = 0; x < 58; ++x) {
                if (a[y * 58 + x] <= 0.0f) continue;
                int nbr = -strong[y * 58 + x];
                for (int dy = -1; dy <= 1; ++dy) {
                    int yy = y + dy;
                    if (yy < 0 || yy >= 20) continue;
                    for (int dx = -1; dx <= 1; ++dx) {
                        int xx = x + dx;
                        if (xx < 0 || xx >= 58) continue;
                        nbr += strong[yy * 58 + xx];
                    }
                }
                if (nbr < 2) a[y * 58 + x] = 0.0f;
            }
        }
        if (fi == 1) {
            for (int pass = 0; pass < 2; ++pass) {
                memset(fill_m, 0, 20u * 58u);
                for (int y = 2; y < 18; ++y) {
                    for (int x = 1; x < 57; ++x) {
                        if (x >= 23 && x < 35) continue;
                        if (a[y * 58 + x] >= 0.95f) continue;
                        int hl = 0, hr = 0, hu = 0, hd = 0;
                        for (int k = (x > 5 ? x - 5 : 0); k < x; ++k) if (a[y * 58 + k] > 0.7f) hl = 1;
                        for (int k = x + 1; k < (x + 6 < 58 ? x + 6 : 58); ++k) if (a[y * 58 + k] > 0.7f) hr = 1;
                        for (int k = (y > 3 ? y - 3 : 0); k < y; ++k) if (a[k * 58 + x] > 0.7f) hu = 1;
                        for (int k = y + 1; k < (y + 4 < 20 ? y + 4 : 20); ++k) if (a[k * 58 + x] > 0.7f) hd = 1;
                        if (hl && hr && hu && hd) fill_m[y * 58 + x] = 1u;
                    }
                }
                for (int i = 0; i < 20 * 58; ++i) if (fill_m[i]) a[i] = 1.0f;
            }
            for (int y = 0; y < 20; ++y) for (int x = 23; x < 35; ++x) a[y * 58 + x] = 0.0f;
        }
        for (int y = 0; y < 20; ++y) {
            for (int x = 0; x < 58; ++x) {
                float av = a[y * 58 + x];
                size_t ei = ((size_t)(fi * 20 + y) * 58u + (size_t)x) * 3u;
                float elum = (0.299f * eb->rgb[ei + 0] + 0.587f * eb->rgb[ei + 1] + 0.114f * eb->rgb[ei + 2]) / 255.0f;
                float r, g, b;
                if (skin_idx == 4 && body_rgb_108) {
                    float tlum = clamp_f(elum * 1.04f, 0.06f, 0.86f);
                    float sc = tlum / col_lum[x];
                    r = clamp_f(col_hue[x][0] * sc, 0.0f, 1.0f);
                    g = clamp_f(col_hue[x][1] * sc, 0.0f, 1.0f);
                    b = clamp_f(col_hue[x][2] * sc, 0.0f, 1.0f);
                    float cw = clamp_f((0.16f - elum) / 0.10f, 0.0f, 1.0f);
                    r = r * (1.0f - cw) + 0.07f * cw;
                    g = g * (1.0f - cw) + 0.14f * cw;
                    b = b * (1.0f - cw) + 0.16f * cw;
                } else {
                    float t = clamp_f((elum - 0.06f) / 0.56f, 0.0f, 1.0f);
                    eval_frog_palette(k_lids[skin_idx < 4 ? skin_idx : 0], 5, t, &r, &g, &b);
                }
                size_t oi = ((size_t)(fi * 20 + y) * 58u + (size_t)x) * 4u;
                out[oi + 0] = clamp_u8(r * 255.0f);
                out[oi + 1] = clamp_u8(g * 255.0f);
                out[oi + 2] = clamp_u8(b * 255.0f);
                out[oi + 3] = (av <= 0.002f) ? 0u : clamp_u8(av * 255.0f);
            }
        }
    }
    free(a); free(strong); free(fill_m); free(brow_med); free(col_hue); free(col_lum);
    *out_w = W; *out_h = H;
    return out;
}

ZcAchSession *zc_ach_session_open(const ZcAchIoCallbacks *io, ZcAchLogFn logger)
{
    if (!io || !io->load_rgb || !io->load_gray) return NULL;
    ZcAchSession *s = (ZcAchSession *)calloc(1, sizeof(ZcAchSession));
    if (!s) return NULL;
    s->io = *io;
    s->logger = logger;

    size_t raw_len_sz = (size_t)ZC_ACH_RECIPES_RAW_SIZE;
    s->raw = (uint8_t *)malloc(raw_len_sz);
    if (!s->raw) { free(s); return NULL; }
#ifdef ZC_ACH_USE_TINY_INFLATE
    int zrc = zc_zlib_uncompress(s->raw, &raw_len_sz, k_zc_ach_recipes_zlib, (size_t)ZC_ACH_RECIPES_ZLIB_SIZE);
    if (zrc != ZCT_OK || raw_len_sz != (size_t)ZC_ACH_RECIPES_RAW_SIZE) {
#else
    uLongf raw_len = (uLongf)raw_len_sz;
    int zrc = uncompress(s->raw, &raw_len, k_zc_ach_recipes_zlib, (uLong)ZC_ACH_RECIPES_ZLIB_SIZE);
    if (zrc != Z_OK || raw_len != (uLongf)ZC_ACH_RECIPES_RAW_SIZE) {
#endif
        if (logger) logger("[ZAC-SYNTH] Failed to decompress recipe stream");
        zc_ach_session_close(s);
        return NULL;
    }
    s->raw_len = (size_t)ZC_ACH_RECIPES_RAW_SIZE;
    s->rew_btn_w  = rd_u16(s->raw + 12);
    s->card_btn_w = rd_u16(s->raw + 14);
    if (s->rew_btn_w < 90 || s->rew_btn_w > 600) s->rew_btn_w = 279;
    if (s->card_btn_w < 90 || s->card_btn_w > 600) s->card_btn_w = 312;

    if (!parse_sections(s->raw, s->raw_len, &s->secs, &s->n_secs)) {
        if (logger) logger("[ZAC-SYNTH] Corrupt recipe stream header");
        zc_ach_session_close(s);
        return NULL;
    }

    int rgb_ok = 0, alp_ok = 0;
    for (int i = 0; i < ZC_ACH_RGB_DONOR_COUNT; ++i) {
        ZcProcBuf b = { 0, 0, NULL };
        if (io->load_rgb(io->ctx, k_rgb_donor_paths[i], &b) && b.data) {
            s->rgb_don[i].w = b.w; s->rgb_don[i].h = b.h; s->rgb_don[i].rgb = b.data;
            rgb_ok++;
        } else if (logger) {
            char msg[192];
            snprintf(msg, sizeof(msg), "[ZAC-SYNTH] Optional/missing RGB donor: %s", k_rgb_donor_paths[i]);
            logger(msg);
        }
    }
    for (int i = 0; i < ZC_ACH_ALPHA_DONOR_COUNT; ++i) {
        ZcProcBuf b = { 0, 0, NULL };
        if (io->load_gray(io->ctx, k_alpha_donor_paths[i], &b) && b.data) {
            s->alp_don[i].w = b.w; s->alp_don[i].h = b.h; s->alp_don[i].gray = b.data;
            alp_ok++;
        } else if (logger) {
            char msg[192];
            snprintf(msg, sizeof(msg), "[ZAC-SYNTH] Optional/missing alpha donor: %s", k_alpha_donor_paths[i]);
            logger(msg);
        }
    }
    if (rgb_ok < 4) {
        if (logger) logger("[ZAC-SYNTH] Too few retail RGB donors available");
        zc_ach_session_close(s);
        return NULL;
    }

    for (int bi = 0; bi < 8; ++bi) {
        const AchRgbDonor *src = &s->rgb_don[k_v3_btn_specs[bi].rgb_id];
        if (!src->rgb) continue;
        int cw = k_v3_btn_specs[bi].cel_w;
        for (int si = 0; si < 3; ++si) {
            int x0 = si * cw;
            int sw = (x0 + cw <= src->w) ? cw : (src->w - x0);
            if (sw <= 0) continue;
            int did = ZC_ACH_RGB_DONOR_COUNT + bi * 3 + si;
            s->rgb_don[did].w = sw;
            s->rgb_don[did].h = src->h;
            s->rgb_don[did].rgb = (uint8_t *)malloc((size_t)sw * (size_t)src->h * 3u);
            if (s->rgb_don[did].rgb) {
                recolor_v3_rgb_u8(src->rgb, src->w, x0, sw, src->h, si, s->rgb_don[did].rgb);
            }
        }
    }

    if (logger) {
        char msg[160];
        snprintf(msg, sizeof(msg), "[ZAC-SYNTH] Session ready: %d/%d RGB donors, %d/%d alpha donors, %d sections",
                 rgb_ok, ZC_ACH_RGB_DONOR_COUNT, alp_ok, ZC_ACH_ALPHA_DONOR_COUNT, s->n_secs);
        logger(msg);
    }
    return s;
}

bool zc_ach_session_build_rgba(ZcAchSession *s, const char *stem, uint8_t **out_rgba, int *out_w, int *out_h)
{
    if (!s || !stem || !out_rgba || !out_w || !out_h) return false;
    *out_rgba = NULL; *out_w = 0; *out_h = 0;

    if (strcmp(stem, "ach_screen_bg") == 0) {
        if (!sess_ensure_ach_bg(s)) return false;
        const int W = 640, H = 480;
        const size_t np = (size_t)W * (size_t)H;
        uint8_t *rgba = (uint8_t *)malloc(np * 4u);
        if (!rgba) return false;
        for (size_t i = 0; i < np; ++i) {
            rgba[i * 4u + 0] = s->ach_bg_u8[i * 3u + 0];
            rgba[i * 4u + 1] = s->ach_bg_u8[i * 3u + 1];
            rgba[i * 4u + 2] = s->ach_bg_u8[i * 3u + 2];
            rgba[i * 4u + 3] = 255u;
        }
        *out_rgba = rgba; *out_w = W; *out_h = H;
        return true;
    }
    if (strcmp(stem, "ach_rewards_bg") == 0) {
        if (!sess_ensure_ach_bg(s)) return false;
        const int W = 640, H = 480;
        const size_t np = (size_t)W * (size_t)H;
        float *rf = (float *)malloc(np * 3u * sizeof(float));
        uint8_t *rgba = (uint8_t *)malloc(np * 4u);
        if (!rf || !rgba) { free(rf); free(rgba); return false; }
        memcpy(rf, s->ach_bg_f, np * 3u * sizeof(float));
        size_t cons = 0;
        for (int sub = 0; sub < 2; ++sub) {
            const RecipeSection *sec = find_sec(s->secs, s->n_secs, TGT_REW_BG, 0, (uint16_t)sub);
            if (sec) apply_rgb_pass(rf, W, H, s->rgb_don, ZC_ACH_TOTAL_RGB_DONORS,
                                    sec->ps, sec->mode_or_blend, sec->flags, sec->op_count,
                                    sec->payload, sec->payload_len, &cons);
        }
        for (size_t i = 0; i < np; ++i) {
            rgba[i * 4u + 0] = clamp_u8(rf[i * 3u + 0]);
            rgba[i * 4u + 1] = clamp_u8(rf[i * 3u + 1]);
            rgba[i * 4u + 2] = clamp_u8(rf[i * 3u + 2]);
            rgba[i * 4u + 3] = 255u;
        }
        free(rf);
        *out_rgba = rgba; *out_w = W; *out_h = H;
        return true;
    }
    if (strcmp(stem, "ach_border_overlay") == 0) {
        if (!sess_ensure_mask_ov(s)) return false;
        *out_rgba = dup_buf(s->ach_ov_rgba, 640u * 480u * 4u);
        *out_w = 640; *out_h = 480;
        return (*out_rgba != NULL);
    }
    if (strcmp(stem, "ach_content_mask") == 0) {
        if (!sess_ensure_mask_ov(s)) return false;
        uint8_t *rgba = (uint8_t *)malloc(640u * 480u * 4u);
        if (!rgba) return false;
        for (size_t i = 0; i < 640u * 480u; ++i) {
            uint8_t m = s->ach_mask_u8[i];
            rgba[i * 4u + 0] = m; rgba[i * 4u + 1] = m; rgba[i * 4u + 2] = m; rgba[i * 4u + 3] = 255u;
        }
        *out_rgba = rgba; *out_w = 640; *out_h = 480;
        return true;
    }
    if (strcmp(stem, "ach_toast_bg") == 0) {
        if (!sess_ensure_ach_bg(s)) return false;
        uint8_t *rgba = (uint8_t *)malloc(210u * 36u * 4u);
        if (!rgba) return false;
        zc_ach_build_toast_bg_210x36(s->ach_bg_u8, 640, 480, rgba);
        *out_rgba = rgba; *out_w = 210; *out_h = 36;
        return true;
    }
    if (strcmp(stem, "ach_btn_back_3state") == 0) {
        const int cw = 93, ch = 33, W = 279;
        if (!s->alp_don[0].gray || s->alp_don[0].w < W) return false;
        uint8_t *rgba = (uint8_t *)calloc((size_t)W * (size_t)ch * 4u, 1);
        if (!rgba) return false;
        for (int si = 0; si < 3; ++si) {
            uint8_t *cel_rgb = s->rgb_don[ZC_ACH_RGB_DONOR_COUNT + si].rgb;
            if (!cel_rgb) continue;
            for (int y = 0; y < ch; ++y) {
                for (int x = 0; x < cw; ++x) {
                    uint8_t *p = rgba + ((size_t)y * (size_t)W + (size_t)(si * cw + x)) * 4u;
                    p[0] = cel_rgb[((size_t)y * (size_t)cw + (size_t)x) * 3u + 0];
                    p[1] = cel_rgb[((size_t)y * (size_t)cw + (size_t)x) * 3u + 1];
                    p[2] = cel_rgb[((size_t)y * (size_t)cw + (size_t)x) * 3u + 2];
                    p[3] = s->alp_don[0].gray[(size_t)y * (size_t)s->alp_don[0].w + (size_t)(si * cw + x)];
                }
            }
        }
        *out_rgba = rgba; *out_w = W; *out_h = ch;
        return true;
    }
    if (strcmp(stem, "ach_btn_rewards_3state") == 0 || strcmp(stem, "ach_btn_card_3state") == 0) {
        int is_card = (strcmp(stem, "ach_btn_card_3state") == 0);
        uint8_t tgt = is_card ? TGT_BTN_CARD : TGT_BTN_REW;
        int W = is_card ? (int)s->card_btn_w : (int)s->rew_btn_w;
        int cw = W / 3, ch = 33;
        size_t cnp = (size_t)cw * (size_t)ch;
        uint8_t *strip = (uint8_t *)calloc((size_t)W * (size_t)ch * 4u, 1);
        float *cf_rgb = (float *)calloc(cnp * 3u, sizeof(float));
        float *cf_a   = (float *)calloc(cnp, sizeof(float));
        uint8_t *gn_base = (uint8_t *)malloc(cnp);
        if (!strip || !cf_rgb || !cf_a || !gn_base) {
            free(strip); free(cf_rgb); free(cf_a); free(gn_base);
            return false;
        }
        size_t cons = 0;
        for (int si = 0; si < 3; ++si) {
            memset(cf_rgb, 0, cnp * 3u * sizeof(float));
            memset(cf_a, 0, cnp * sizeof(float));
            const RecipeSection *r4 = find_sec(s->secs, s->n_secs, tgt, 0, (uint16_t)(si * 2 + 0));
            const RecipeSection *r2 = find_sec(s->secs, s->n_secs, tgt, 0, (uint16_t)(si * 2 + 1));
            if (r4) apply_rgb_pass(cf_rgb, cw, ch, s->rgb_don, ZC_ACH_TOTAL_RGB_DONORS, r4->ps, r4->mode_or_blend, r4->flags, r4->op_count, r4->payload, r4->payload_len, &cons);
            if (r2) apply_rgb_pass(cf_rgb, cw, ch, s->rgb_don, ZC_ACH_TOTAL_RGB_DONORS, r2->ps, r2->mode_or_blend, r2->flags, r2->op_count, r2->payload, r2->payload_len, &cons);
            const RecipeSection *a4 = find_sec(s->secs, s->n_secs, tgt, 1, (uint16_t)(si * 2 + 0));
            const RecipeSection *a2 = find_sec(s->secs, s->n_secs, tgt, 1, (uint16_t)(si * 2 + 1));
            if (a4) apply_alpha_pass(cf_a, cw, ch, s->alp_don, ZC_ACH_ALPHA_DONOR_COUNT, a4->ps, a4->step, a4->mode_or_blend, a4->flags, a4->op_count, a4->payload, a4->payload_len, &cons);
            if (s->alp_don[1].gray) {
                resize_gray_bilinear(s->alp_don[1].gray, s->alp_don[1].w, s->alp_don[1].h, si * 94, 94, gn_base, cw, ch);
                for (size_t i = 0; i < cnp; ++i) {
                    if (fabsf((float)gn_base[i] - cf_a[i]) <= 2.0f) cf_a[i] = (float)gn_base[i];
                }
            }
            if (a2) apply_alpha_pass(cf_a, cw, ch, s->alp_don, ZC_ACH_ALPHA_DONOR_COUNT, a2->ps, a2->step, a2->mode_or_blend, a2->flags, a2->op_count, a2->payload, a2->payload_len, &cons);
            for (int y = 0; y < ch; ++y) {
                for (int x = 0; x < cw; ++x) {
                    size_t si_px = (size_t)y * (size_t)cw + (size_t)x;
                    uint8_t *p = strip + ((size_t)y * (size_t)W + (size_t)(si * cw + x)) * 4u;
                    p[0] = clamp_u8(cf_rgb[si_px * 3u + 0]);
                    p[1] = clamp_u8(cf_rgb[si_px * 3u + 1]);
                    p[2] = clamp_u8(cf_rgb[si_px * 3u + 2]);
                    p[3] = clamp_u8(cf_a[si_px]);
                }
            }
        }
        free(cf_rgb); free(cf_a); free(gn_base);
        *out_rgba = strip; *out_w = W; *out_h = ch;
        return true;
    }
    if (strcmp(stem, "ach_tile_frames_44") == 0) {
        uint8_t *fr = (uint8_t *)malloc(264u * 44u * 4u);
        if (!fr) return false;
        zc_ach_build_tile_frames_44(fr);
        *out_rgba = fr; *out_w = 264; *out_h = 44;
        return true;
    }
    if (strcmp(stem, "ach_tier_pips_8") == 0) {
        uint8_t *pp = (uint8_t *)malloc(48u * 8u * 4u);
        if (!pp) return false;
        zc_ach_build_tier_pips_8(pp);
        *out_rgba = pp; *out_w = 48; *out_h = 8;
        return true;
    }
    if (strcmp(stem, "ach_icons_atlas_40") == 0 || strcmp(stem, "ach_icons_atlas_locked_40") == 0) {
        if (!sess_ensure_icons_atlas(s, 0)) return false;
        const int W = 320, H = 240;
        if (strcmp(stem, "ach_icons_atlas_locked_40") == 0) {
            uint8_t *lk = (uint8_t *)malloc((size_t)W * (size_t)H * 4u);
            if (!lk) return false;
            zc_ach_build_locked_atlas(s->icons_rgba, W, H, lk);
            *out_rgba = lk;
        } else {
            *out_rgba = dup_buf(s->icons_rgba, (size_t)W * (size_t)H * 4u);
        }
        *out_w = W; *out_h = H;
        return (*out_rgba != NULL);
    }
    if (strcmp(stem, "ach_reward_icons_40") == 0 || strcmp(stem, "ach_reward_icons_locked_40") == 0) {
        if (!sess_ensure_icons_atlas(s, 1)) return false;
        const int W = 240, H = 160;
        if (strcmp(stem, "ach_reward_icons_locked_40") == 0) {
            uint8_t *lk = (uint8_t *)malloc((size_t)W * (size_t)H * 4u);
            if (!lk) return false;
            zc_ach_build_locked_atlas(s->rew_ic_rgba, W, H, lk);
            *out_rgba = lk;
        } else {
            *out_rgba = dup_buf(s->rew_ic_rgba, (size_t)W * (size_t)H * 4u);
        }
        *out_w = W; *out_h = H;
        return (*out_rgba != NULL);
    }
    if (strcmp(stem, "ach_mm_trophies_6x3_sheet") == 0) {
        const int CW = 128, CH = 192, SW = CW * 6, SH = CH * 3;
        const size_t cnp = (size_t)CW * (size_t)CH;
        uint8_t *sheet = (uint8_t *)calloc((size_t)SW * (size_t)SH * 4u, 1);
        float *n_rgb = (float *)malloc(cnp * 3u * sizeof(float));
        float *n_a   = (float *)malloc(cnp * sizeof(float));
        float *s_rgb = (float *)malloc(cnp * 3u * sizeof(float));
        float *s_a   = (float *)malloc(cnp * sizeof(float));
        float *syn_a = (float *)malloc(cnp * sizeof(float));
        if (!sheet || !n_rgb || !n_a || !s_rgb || !s_a || !syn_a) {
            free(sheet); free(n_rgb); free(n_a); free(s_rgb); free(s_a); free(syn_a);
            return false;
        }
        size_t cons = 0;
        for (int ti = 0; ti < 6; ++ti) {
            for (size_t i = 0; i < cnp; ++i) {
                n_rgb[i * 3u + 0] = 28.0f; n_rgb[i * 3u + 1] = 30.0f; n_rgb[i * 3u + 2] = 26.0f;
                n_a[i] = 0.0f;
            }
            for (int p = 0; p < 3; ++p) {
                const RecipeSection *rs = find_sec(s->secs, s->n_secs, TGT_TROPHIES, 0, (uint16_t)(ti * 3 + p));
                if (rs) apply_rgb_pass(n_rgb, CW, CH, s->rgb_don, ZC_ACH_TOTAL_RGB_DONORS, rs->ps, rs->mode_or_blend, rs->flags, rs->op_count, rs->payload, rs->payload_len, &cons);
            }
            for (int p = 0; p < 2; ++p) {
                const RecipeSection *as = find_sec(s->secs, s->n_secs, TGT_TROPHIES, 1, (uint16_t)(ti * 2 + p));
                if (as) apply_alpha_pass(n_a, CW, CH, s->alp_don, ZC_ACH_ALPHA_DONOR_COUNT, as->ps, as->step, as->mode_or_blend, as->flags, as->op_count, as->payload, as->payload_len, &cons);
            }
            for (int y = 0; y < CH; ++y) {
                for (int x = 0; x < CW; ++x) {
                    size_t i = (size_t)y * (size_t)CW + (size_t)x;
                    uint8_t *p = sheet + ((size_t)y * (size_t)SW + (size_t)(ti * CW + x)) * 4u;
                    p[0] = clamp_u8(n_rgb[i * 3u + 0]); p[1] = clamp_u8(n_rgb[i * 3u + 1]);
                    p[2] = clamp_u8(n_rgb[i * 3u + 2]); p[3] = clamp_u8(n_a[i]);
                }
            }
            unify_trophy_grass_row0(sheet, ti, CW, CH, SW);
            for (int y = 0; y < CH; ++y) {
                for (int x = 0; x < CW; ++x) {
                    size_t i = (size_t)y * (size_t)CW + (size_t)x;
                    const uint8_t *p = sheet + ((size_t)y * (size_t)SW + (size_t)(ti * CW + x)) * 4u;
                    n_rgb[i * 3u + 0] = (float)p[0]; n_rgb[i * 3u + 1] = (float)p[1];
                    n_rgb[i * 3u + 2] = (float)p[2]; n_a[i] = (float)p[3];
                }
            }
            for (int si = 1; si <= 2; ++si) {
                derive_trophy_state(n_rgb, n_a, ti, si == 2, s_rgb, s_a);
                for (int y = 0; y < CH; ++y) {
                    for (int x = 0; x < CW; ++x) {
                        size_t i = (size_t)y * (size_t)CW + (size_t)x;
                        uint8_t *p = sheet + ((size_t)(si * CH + y) * (size_t)SW + (size_t)(ti * CW + x)) * 4u;
                        p[0] = clamp_u8(s_rgb[i * 3u + 0]); p[1] = clamp_u8(s_rgb[i * 3u + 1]);
                        p[2] = clamp_u8(s_rgb[i * 3u + 2]); p[3] = clamp_u8(s_a[i]);
                    }
                }
            }
        }
        free(n_rgb); free(n_a); free(s_rgb); free(s_a); free(syn_a);
        *out_rgba = sheet; *out_w = SW; *out_h = SH;
        return true;
    }
    if (strcmp(stem, "ach_card_trophies_6x1_sheet") == 0) {
        const int CW = 128, CH = 228, SW = CW * 6;
        const size_t cnp = (size_t)CW * (size_t)CH;
        if (!find_sec(s->secs, s->n_secs, TGT_CARD_TROPHIES, 0, 0)) return false;
        uint8_t *sheet = (uint8_t *)calloc((size_t)SW * (size_t)CH * 4u, 1);
        float *n_rgb = (float *)malloc(cnp * 3u * sizeof(float));
        float *n_a   = (float *)malloc(cnp * sizeof(float));
        if (!sheet || !n_rgb || !n_a) { free(sheet); free(n_rgb); free(n_a); return false; }
        size_t cons = 0;
        for (int ti = 0; ti < 6; ++ti) {
            for (size_t i = 0; i < cnp; ++i) {
                n_rgb[i * 3u + 0] = 28.0f; n_rgb[i * 3u + 1] = 30.0f; n_rgb[i * 3u + 2] = 26.0f;
                n_a[i] = 0.0f;
            }
            for (int p = 0; p < 3; ++p) {
                const RecipeSection *rs = find_sec(s->secs, s->n_secs, TGT_CARD_TROPHIES, 0, (uint16_t)(ti * 3 + p));
                if (rs) apply_rgb_pass(n_rgb, CW, CH, s->rgb_don, ZC_ACH_TOTAL_RGB_DONORS, rs->ps, rs->mode_or_blend, rs->flags, rs->op_count, rs->payload, rs->payload_len, &cons);
            }
            for (int p = 0; p < 2; ++p) {
                const RecipeSection *as = find_sec(s->secs, s->n_secs, TGT_CARD_TROPHIES, 1, (uint16_t)(ti * 2 + p));
                if (as) apply_alpha_pass(n_a, CW, CH, s->alp_don, ZC_ACH_ALPHA_DONOR_COUNT, as->ps, as->step, as->mode_or_blend, as->flags, as->op_count, as->payload, as->payload_len, &cons);
            }
            for (int y = 0; y < CH; ++y) {
                for (int x = 0; x < CW; ++x) {
                    size_t i = (size_t)y * (size_t)CW + (size_t)x;
                    uint8_t *p = sheet + ((size_t)y * (size_t)SW + (size_t)(ti * CW + x)) * 4u;
                    p[0] = clamp_u8(n_rgb[i * 3u + 0]); p[1] = clamp_u8(n_rgb[i * 3u + 1]);
                    p[2] = clamp_u8(n_rgb[i * 3u + 2]); p[3] = clamp_u8(n_a[i]);
                }
            }
        }
        free(n_rgb); free(n_a);
        *out_rgba = sheet; *out_w = SW; *out_h = CH;
        return true;
    }
    if (strncmp(stem, "ach_frog_", 9) == 0) {
        static const char *const k_skins[5] = { "emerald", "obsidian", "sungod", "cosmic", "prismatic" };
        for (int si = 0; si < 5; ++si) {
            size_t sl = strlen(k_skins[si]);
            if (strncmp(stem + 9, k_skins[si], sl) != 0) continue;
            const char *suf = stem + 9 + sl;
            if (suf[0] == '\0') {
                if (!sess_ensure_frog_strip(s)) return false;
                /* Respect third-party mods with non-108x108 frog geometry */
                if (s->rgb_don[32].rgb && (s->rgb_don[32].w != 108 || s->rgb_don[32].h != 108)) return false;
                uint8_t *rgba = (uint8_t *)malloc(108u * 108u * 4u);
                if (!rgba) return false;
                for (int y = 0; y < 108; ++y) {
                    for (int x = 0; x < 108; ++x) {
                        size_t sp = ((size_t)y * 540u + (size_t)(si * 108 + x)) * 3u;
                        size_t dp = ((size_t)y * 108u + (size_t)x);
                        uint8_t a = (s->alp_don[17].gray && s->alp_don[17].w == 108 && s->alp_don[17].h == 108)
                                  ? s->alp_don[17].gray[dp] : 255u;
                        rgba[dp * 4u + 0] = s->frog_strip[sp + 0];
                        rgba[dp * 4u + 1] = s->frog_strip[sp + 1];
                        rgba[dp * 4u + 2] = s->frog_strip[sp + 2];
                        rgba[dp * 4u + 3] = a;
                    }
                }
                *out_rgba = rgba; *out_w = 108; *out_h = 108;
                return true;
            }
            if (strcmp(suf, "_top") == 0) {
                if (!sess_ensure_frog_strip(s)) return false;
                if (s->rgb_don[32].rgb && (s->rgb_don[32].w != 108 || s->rgb_don[32].h != 108)) return false;
                sess_ensure_extra_frog_donors(s);
                uint8_t *rgba = (uint8_t *)malloc(46u * 63u * 4u);
                if (!rgba) return false;
                for (int y = 0; y < 63; ++y) {
                    for (int x = 0; x < 46; ++x) {
                        size_t sp = ((size_t)(12 + y) * 540u + (size_t)(si * 108 + 31 + x)) * 3u;
                        size_t dp = (size_t)y * 46u + (size_t)x;
                        uint8_t a = (s->hatchback_alp.gray && s->hatchback_alp.w == 46 && s->hatchback_alp.h == 63)
                                  ? s->hatchback_alp.gray[dp] : 255u;
                        rgba[dp * 4u + 0] = s->frog_strip[sp + 0];
                        rgba[dp * 4u + 1] = s->frog_strip[sp + 1];
                        rgba[dp * 4u + 2] = s->frog_strip[sp + 2];
                        rgba[dp * 4u + 3] = a;
                    }
                }
                *out_rgba = rgba; *out_w = 46; *out_h = 63;
                return true;
            }
            if (strcmp(suf, "_tongue") == 0) {
                sess_ensure_extra_frog_donors(s);
                *out_rgba = build_frog_tongue_rgba(si, &s->tongue_rgb, &s->tongue_alp, out_w, out_h);
                return (*out_rgba != NULL);
            }
            if (strcmp(suf, "_eyeblink") == 0) {
                sess_ensure_extra_frog_donors(s);
                uint8_t *body_cell = NULL;
                if (si == 4 && sess_ensure_frog_strip(s)) {
                    body_cell = (uint8_t *)malloc(108u * 108u * 3u);
                    if (body_cell) {
                        for (int y = 0; y < 108; ++y) {
                            memcpy(body_cell + (size_t)y * 108u * 3u,
                                   s->frog_strip + ((size_t)y * 540u + (size_t)(si * 108)) * 3u,
                                   108u * 3u);
                        }
                    }
                }
                *out_rgba = build_frog_eyeblink_rgba(si, &s->eyeblink_rgb, &s->rgb_don[32], body_cell, out_w, out_h);
                free(body_cell);
                return (*out_rgba != NULL);
            }
            break;
        }
    }
    return false;
}

void zc_ach_session_close(ZcAchSession *s)
{
    if (!s) return;
    for (int i = 0; i < ZC_ACH_TOTAL_RGB_DONORS; ++i) free(s->rgb_don[i].rgb);
    for (int i = 0; i < ZC_ACH_ALPHA_DONOR_COUNT; ++i) free(s->alp_don[i].gray);
    free(s->tongue_rgb.rgb);
    free(s->tongue_alp.gray);
    free(s->eyeblink_rgb.rgb);
    free(s->hatchback_alp.gray);
    free(s->ach_bg_f);
    free(s->ach_bg_u8);
    free(s->ach_mask_u8);
    free(s->ach_ov_rgba);
    free(s->icons_rgba);
    free(s->rew_ic_rgba);
    free(s->frog_strip);
    free(s->secs);
    free(s->raw);
    free(s);
}
