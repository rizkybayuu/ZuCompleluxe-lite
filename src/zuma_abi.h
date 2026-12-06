/*
 * ZuCompleluxe Cross-Edition Host ABI Contract (Full & Lite)
 * Copyright (c) 2026 Rizky Bayuu and ZuCompleluxe Contributors.
 *
 * Licensed under the GNU General Public License, Version 3 (GPLv3),
 * with the Additional Permission under GPLv3 Section 7 for Non-Commercial
 * Runtime Interoperability (see LICENSE.md).
 */
#ifndef ZUMA_ABI_H
#define ZUMA_ABI_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define ZUMA_ABI_MAGIC         0x4942415Au /* 'ZABI' */
#define ZUMA_ABI_VER           1u
#define ZUMA_ABI_ZDATA_OFFSET  0xC80u

#define ZUMA_ED_VC70_1001      0u
#define ZUMA_ED_VC80_STEAM     1u
#define ZUMA_ED_VC80_POPCAP    2u

#define ZUMA_ABI_F_VC80        (1u << 0)
#define ZUMA_ABI_F_SSO_STRING  (1u << 1)

typedef struct {
    uint32_t magic;          /* 0x00: ZUMA_ABI_MAGIC */
    uint32_t version;        /* 0x04: ZUMA_ABI_VER */
    uint32_t size;           /* 0x08: sizeof(ZumaAbiHeader) */
    uint32_t edition;        /* 0x0C: ZUMA_ED_* */
    uint32_t flags;          /* 0x10: ZUMA_ABI_F_* */
    uint32_t widget_bias;    /* 0x14: 0x00 (VC70) or 0x30 (VC80) */
    uint32_t app_bias;       /* 0x18: 0x00 / 0x154 (Steam) / 0x15C (PopCap 1.1) */
    uint32_t dd_bits_offset; /* 0x1C: 0x48 (VC70) or 0x70 (VC80) */
    uint32_t str_assign_rva; /* 0x20: Sexy/std::string::assign RVA (or 0) */
    uint32_t str_free_rva;   /* 0x24: optional helper RVA (0 if unused) */
    uint32_t zuma_app_rva;   /* 0x28: gSexyAppBase global ptr RVA (or 0) */
    uint32_t sexy_get_image_rva;     /* 0x2C: SexyAppBase::GetImage RVA */
    uint32_t operator_new_rva;       /* 0x30: CRT operator new RVA */
    uint32_t ddimage_ctor_rva;       /* 0x34: DDImage::DDImage RVA */
    uint32_t ddimage_dtor_rva;       /* 0x38: DDImage::~DDImage RVA */
    uint32_t ddimage_vtbl_rva;       /* 0x3C: DDImage::vftable RVA */
    uint32_t imagelib_ctor_rva;      /* 0x40: ImageLib::Image::Image RVA */
    uint32_t imagelib_getimage_rva;  /* 0x44: ImageLib::GetImage RVA */
    uint32_t resmgr_doloadimage_rva; /* 0x48: ResourceManager::DoLoadImage RVA */
    uint32_t widgetmgr_drawscreen_rva;/* 0x4C: WidgetManager::DrawScreen RVA */
    uint32_t gfx_draw_xy_rva;        /* 0x50: Graphics::DrawImage(img,x,y) RVA */
    uint32_t gfx_draw_src_rva;       /* 0x54: Graphics::DrawImage(img,x,y,src) RVA */
    uint32_t gfx_draw_dst_src_rva;   /* 0x58: Graphics::DrawImage(img,dst,src) RVA */
    uint32_t gfx_draw_fxy_rva;       /* 0x5C: Graphics::DrawImageF(img,x,y) RVA */
    uint32_t gfx_set_draw_mode_rva;  /* 0x60: Graphics::SetDrawMode RVA */
    uint32_t app_set_cursor_rva;     /* 0x64: SexyAppBase::SetCursor RVA */
    uint32_t resmgr_imgmap_offset;   /* 0x68: ResourceManager::mImageMap._Myhead off */
    uint32_t wm_mouse_y_offset;      /* 0x6C: WidgetManager::mLastMouseY off */
} ZumaAbiHeader;

/*
 * Detects a plaintext PE32 embedded inside a PopCap/Steam !popcapdrmprotect! container.
 * Returns 1 and sets *out_off / *out_len to the inner PE32 byte range when present; returns 0 otherwise.
 */
static inline int zuma_slice_popcap_container_pe(
    const uint8_t *raw,
    size_t raw_size,
    size_t *out_off,
    size_t *out_len
) {
    if (out_off) *out_off = 0;
    if (out_len) *out_len = raw_size;
    if (!raw || raw_size < 0x1000u) return 0;
    if (raw[0] != 'M' || raw[1] != 'Z') return 0;

    uint32_t lfanew = (uint32_t)raw[0x3C] | ((uint32_t)raw[0x3D] << 8) |
                      ((uint32_t)raw[0x3E] << 16) | ((uint32_t)raw[0x3F] << 24);
    if (lfanew < 0x40u || (size_t)lfanew + 24u + 96u > raw_size) return 0;
    if (memcmp(raw + lfanew, "PE\0\0", 4) != 0) return 0;

    uint16_t nsec = (uint16_t)raw[lfanew + 6u] | ((uint16_t)raw[lfanew + 7u] << 8);
    uint16_t opt_sz = (uint16_t)raw[lfanew + 20u] | ((uint16_t)raw[lfanew + 21u] << 8);
    size_t sh_off = (size_t)lfanew + 24u + (size_t)opt_sz;
    if (nsec == 0 || nsec > 64u || sh_off + (size_t)nsec * 40u > raw_size) return 0;

    size_t outer_end = 0;
    for (uint16_t i = 0; i < nsec; ++i) {
        const uint8_t *sh = raw + sh_off + (size_t)i * 40u;
        uint32_t rsz = (uint32_t)sh[16] | ((uint32_t)sh[17] << 8) |
                       ((uint32_t)sh[18] << 16) | ((uint32_t)sh[19] << 24);
        uint32_t roff = (uint32_t)sh[20] | ((uint32_t)sh[21] << 8) |
                        ((uint32_t)sh[22] << 16) | ((uint32_t)sh[23] << 24);
        if (roff > 0 && rsz > 0) {
            size_t e = (size_t)roff + (size_t)rsz;
            if (e > outer_end) outer_end = e;
        }
    }
    if (outer_end == 0 || outer_end + 0x200u >= raw_size) return 0;

    static const char k_magic[18] = "!popcapdrmprotect!";
    size_t m_lim = outer_end + 0x4000u;
    if (m_lim > raw_size - 18u) m_lim = raw_size - 18u;
    size_t marker_off = (size_t)-1;
    for (size_t i = outer_end; i <= m_lim; ++i) {
        if (raw[i] == '!' && memcmp(raw + i, k_magic, 18) == 0) {
            marker_off = i;
            break;
        }
    }
    if (marker_off == (size_t)-1) return 0;

    size_t scan_lo = marker_off + 18u;
    size_t scan_hi = marker_off + 0x600u;
    if (scan_hi > raw_size - 0x200u) scan_hi = raw_size - 0x200u;
    for (size_t cand = scan_lo; cand <= scan_hi; ++cand) {
        if (raw[cand] != 'M' || raw[cand + 1] != 'Z') continue;
        uint32_t ilfa = (uint32_t)raw[cand + 0x3C] | ((uint32_t)raw[cand + 0x3D] << 8) |
                        ((uint32_t)raw[cand + 0x3E] << 16) | ((uint32_t)raw[cand + 0x3F] << 24);
        if (ilfa < 0x40u || ilfa > 0x400u || cand + ilfa + 24u + 96u > raw_size) continue;
        const uint8_t *nt = raw + cand + ilfa;
        if (memcmp(nt, "PE\0\0", 4) != 0) continue;
        uint16_t mach = (uint16_t)nt[4] | ((uint16_t)nt[5] << 8);
        uint16_t mag = (uint16_t)nt[24] | ((uint16_t)nt[25] << 8);
        if (mach != 0x014Cu || mag != 0x010Bu) continue;
        uint16_t insec = (uint16_t)nt[6] | ((uint16_t)nt[7] << 8);
        uint16_t iopt = (uint16_t)nt[20] | ((uint16_t)nt[21] << 8);
        size_t ish = cand + ilfa + 24u + (size_t)iopt;
        if (insec == 0 || insec > 32u || ish + (size_t)insec * 40u > raw_size) continue;
        size_t iend = 0;
        for (uint16_t k = 0; k < insec; ++k) {
            const uint8_t *sh = raw + ish + (size_t)k * 40u;
            uint32_t rsz = (uint32_t)sh[16] | ((uint32_t)sh[17] << 8) |
                           ((uint32_t)sh[18] << 16) | ((uint32_t)sh[19] << 24);
            uint32_t roff = (uint32_t)sh[20] | ((uint32_t)sh[21] << 8) |
                            ((uint32_t)sh[22] << 16) | ((uint32_t)sh[23] << 24);
            if (roff > 0 && rsz > 0) {
                size_t e = (size_t)roff + (size_t)rsz;
                if (e > iend) iend = e;
            }
        }
        if (iend >= 0x10000u && cand + iend <= raw_size) {
            if (out_off) *out_off = cand;
            if (out_len) *out_len = iend;
            return 1;
        }
    }
    return 0;
}

/*
 * Reads a C string pointer and length from an MSVC 2003/2005 std::string (sizeof == 0x1C)
 * where +0x04 holds inline char[16] or heap ptr, +0x14 holds size, and +0x18 holds res.
 */
static inline const char *zuma_stdstr_cstr(const void *str_ptr, uint32_t *out_len)
{
    if (out_len) *out_len = 0;
    if (!str_ptr) return NULL;
    const uint8_t *p = (const uint8_t *)str_ptr;
    uint32_t size = 0, res = 0;
    memcpy(&size, p + 0x14u, sizeof(size));
    memcpy(&res, p + 0x18u, sizeof(res));
    if (size > res || size > 4096u) return NULL;
    const char *s = NULL;
    if (res < 0x10u) {
        s = (const char *)(p + 4u);
    } else {
        memcpy(&s, p + 4u, sizeof(s));
        if (!s) return NULL;
    }
    if (out_len) *out_len = size;
    return s;
}

#ifdef _WIN32
#include <windows.h>

static inline const ZumaAbiHeader *zuma_get_abi(void)
{
    static const ZumaAbiHeader *s_hdr = NULL;
    static int s_init = 0;
    if (s_init) return s_hdr;
    s_init = 1;

    const uint8_t *base = (const uint8_t *)GetModuleHandleA(NULL);
    if (!base) return NULL;
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) return NULL;
    const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return NULL;

    const IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (memcmp(sec[i].Name, ".zdata\0\0", 8) == 0) {
            uint32_t sec_sz = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
            if (sec_sz >= ZUMA_ABI_ZDATA_OFFSET + 0x2Cu) {
                const ZumaAbiHeader *hdr = (const ZumaAbiHeader *)(base + sec[i].VirtualAddress + ZUMA_ABI_ZDATA_OFFSET);
                if (hdr->magic == ZUMA_ABI_MAGIC &&
                    hdr->version == ZUMA_ABI_VER &&
                    hdr->size >= 0x2Cu) {
                    s_hdr = hdr;
                }
            }
            break;
        }
    }
    return s_hdr;
}

static inline uint32_t zuma_abi_edition(void)
{
    const ZumaAbiHeader *a = zuma_get_abi();
    return a ? a->edition : ZUMA_ED_VC70_1001;
}

static inline int zuma_abi_is_steam(void)
{
    return zuma_abi_edition() == ZUMA_ED_VC80_STEAM ? 1 : 0;
}

static inline int zuma_abi_is_vc80(void)
{
    const ZumaAbiHeader *a = zuma_get_abi();
    return (a && (a->flags & ZUMA_ABI_F_VC80)) ? 1 : 0;
}

static inline uint32_t zuma_abi_widget_bias(void)
{
    const ZumaAbiHeader *a = zuma_get_abi();
    return a ? a->widget_bias : 0u;
}

static inline uint32_t zuma_abi_app_bias(void)
{
    const ZumaAbiHeader *a = zuma_get_abi();
    return a ? a->app_bias : 0u;
}
#endif /* _WIN32 */

#endif /* ZUMA_ABI_H */
