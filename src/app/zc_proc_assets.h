#ifndef ZC_PROC_ASSETS_H
#define ZC_PROC_ASSETS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int w;
    int h;
    uint8_t *data;
} ZcProcBuf;

typedef struct {
    int w;
    int h;
    const uint8_t *data;
} ZcProcImg;

void zc_proc_buf_free(ZcProcBuf *buf);

/* Category A1 (22 Menubar tiles, pure retail Menubar.jpg + _Menubar.gif):
 * Output slots [0..10]:
 *   0..3  = bridge_a, bridge_b, bridge_c, bridge_d
 *   4..6  = swirl_15px, swirl_26px_b, swirl_26px_c
 *   7..8  = pillar_l, pillar_r
 *   9..10 = bottom_l, bottom_r
 * Works identically on packed 24bpp RGB or BGR input buffers.
 */
bool zc_proc_synthesize_menubar_tiles(
    const uint8_t *mb_rgb, int mb_w, int mb_h,
    const uint8_t *mb_mask,
    ZcProcBuf out_rgb[11], ZcProcBuf out_mask[11]
);

/* Category A3 (tut_mouse_m.jpg 40x29, canonical 24bpp RGB from retail tut_mouse_r.jpg). */
bool zc_proc_generate_tut_mouse_m(
    const uint8_t *tr_rgb, int w, int h, uint8_t *out_rgb
);

/* Category A2 (helpfront_dev.jpg 640x480 RGB, _helpfront_dev.gif 640x480 gray,
 * helpback_dev.jpg 618x363 RGB) from vanilla helpfront.jpg, _helpfront.gif, helpback.jpg.
 */
bool zc_proc_generate_help_dev(
    const uint8_t *hf_rgb, const uint8_t *hfa_gray, const uint8_t *hb_rgb,
    uint8_t *out_hf_rgb, uint8_t *out_hfa_gray, uint8_t *out_hb_rgb
);

/* Category B (advtemple5.jpg & _advtemple5.gif, 391x100 canonical RGB + gray):
 * Required rgb_donors[11] order:
 *   [0] advtemple4.jpg, [1] advtemple1.jpg, [2] advtemple2.jpg, [3] advtemple3.jpg,
 *   [4] advmiddle.jpg,
 *   [5..7] advdoor4A..C.jpg, [8..10] advdoor1A..C.jpg
 * Required alpha_donors[4] order:
 *   [0] _advtemple4.gif, [1] _advtemple1.gif, [2] _advtemple2.gif, [3] _advtemple3.gif
 */
bool zc_proc_generate_advtemple5(
    const ZcProcImg *rgb_donors, int n_rgb,
    const ZcProcImg *alpha_donors, int n_alpha,
    uint8_t *out_rgb_391x100, uint8_t *out_alpha_391x100
);

/* Category B (advdoor5.jpg, 192x50 canonical RGB):
 * Required door_donors[8] order:
 *   [0..2] advdoor4A..C.jpg, [3..5] advdoor1A..C.jpg, [6] advtemple4.jpg, [7] advtemple1.jpg
 */
bool zc_proc_generate_advdoor5(
    const ZcProcImg *door_donors, int n_door,
    uint8_t *out_rgb_192x50
);

/* Procedural 3-theme mutually-seamless stone outscreen strip (480x160 canonical 24bpp RGB):
 *   [0..159]   = Outscreen 1 (Ball Symbols 1..4: Blue, Yellow, Red, Green)
 *   [160..319] = Outscreen 2 (Ball Symbols 5..8: Purple, White, Orange, Navy)
 *   [320..479] = Outscreen 3 (Ball Symbols 9..12: Cyan, Black, Cream, Brown)
 * Required retail donors: hb (helpback.jpg), hf (helpfront.jpg), mb (Menubar.jpg), at1 (advtemple1.jpg).
 * Optional donor: ba_sym (_baSymbol.jpg 384x32); if NULL, renders clean stone masonry without symbols.
 */
bool zc_proc_generate_outscreen_strip(
    const ZcProcImg *hb, const ZcProcImg *hf,
    const ZcProcImg *mb, const ZcProcImg *at1,
    const ZcProcImg *ba_sym,
    uint8_t *out_rgb_480x160
);

#ifdef __cplusplus
}
#endif

#endif /* ZC_PROC_ASSETS_H */
