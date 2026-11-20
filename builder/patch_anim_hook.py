"""patch_anim_hook.py - Installs animated WebP hooks & PNG->JPG->GIF hierarchy swap into Zuma.exe.

Uses 100% unique AOB resolution (zero hardcoded virtual addresses).
Section .anim is PURE CODE with characteristics 0x60000020 (CODE | EXECUTE | READ).
Also flips ImageLib::GetImage default fallback order from .jpg->.png->.gif to
.png->.jpg->.gif for BOTH Full and --lite builds; zumawebploader.dll prepends
.webp on top for Full builds (.webp -> .png -> .jpg -> .gif).
"""

import sys
import os
import re
import struct

sys.path.append(os.path.dirname(__file__))
from pe_util import PEFile, align

ANIM_CHARS = 0x60000020  # IMAGE_SCN_CNT_CODE | IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ

def _rx(sig_hex):
    parts = []
    for tok in sig_hex.split():
        if tok in ('?', '??'):
            parts.append(b'.')
        else:
            parts.append(re.escape(bytes([int(tok, 16)])))
    return b''.join(parts)

def _find_unique_aob(pe, name, sig_hex):
    data = bytes(pe.data)
    matches = list(re.finditer(_rx(sig_hex), data, re.DOTALL))
    if len(matches) != 1:
        raise RuntimeError(f"Unique AOB for '{name}' expected 1 match, found {len(matches)}!")
    off = matches[0].start()
    va = pe.image_base + pe.offset_to_rva(off)
    return off, va

def patch_png_jpg_hierarchy(pe):
    """Swap .jpg <-> .png probe order inside ImageLib::GetImage -> .png -> .jpg -> .gif."""
    gi_off, gi_va = _find_unique_aob(
        pe, "ImageLib::GetImage",
        "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 "
        "81 EC 28 01 00 00 A1 ?? ?? ?? ?? 33 45 04 53 56 8B 75 08"
    )
    sub = bytes(pe.data[gi_off : gi_off + 0x320])
    m_jpg = list(re.finditer(_rx("83 7D E0 10 8B 45 CC C7 45 E4 00 00 00 00 73 03 8D 45 CC 68 ?? ?? ?? ?? 50 E8"), sub, re.DOTALL))
    m_png = list(re.finditer(_rx("83 7D E0 10 8B 45 CC 73 03 8D 45 CC 68 ?? ?? ?? ?? 50 E8"), sub, re.DOTALL))
    if len(m_jpg) != 1 or len(m_png) != 1:
        raise RuntimeError(f"ImageLib::GetImage JPG/PNG branch AOB mismatch (jpg={len(m_jpg)}, png={len(m_png)})")

    jpg_base = gi_off + m_jpg[0].start()
    png_base = gi_off + m_png[0].start()

    jpg_p1 = jpg_base + 20
    jpg_p2 = jpg_base + 45
    jpg_call = jpg_base + 70
    png_p1 = png_base + 13
    png_p2 = png_base + 38
    png_call = png_base + 63

    if pe.data[jpg_call] != 0xE8 or pe.data[png_call] != 0xE8:
        raise RuntimeError("Call opcode mismatch during PNG->JPG hierarchy swap")

    va_str1 = struct.unpack_from("<I", pe.data, jpg_p1)[0]
    off_str1 = pe.va_to_offset(va_str1)
    if off_str1 is not None and pe.data[off_str1 : off_str1 + 4].lower() == b'.png':
        print("[INFO] ImageLib::GetImage already prioritized .png -> .jpg -> .gif.")
        return

    va_jpg_str1 = struct.unpack_from("<I", pe.data, jpg_p1)[0]
    va_jpg_str2 = struct.unpack_from("<I", pe.data, jpg_p2)[0]
    va_png_str1 = struct.unpack_from("<I", pe.data, png_p1)[0]
    va_png_str2 = struct.unpack_from("<I", pe.data, png_p2)[0]

    call1_va = pe.image_base + pe.offset_to_rva(jpg_call)
    call2_va = pe.image_base + pe.offset_to_rva(png_call)
    target1 = (call1_va + 5 + struct.unpack_from("<i", pe.data, jpg_call + 1)[0]) & 0xFFFFFFFF
    target2 = (call2_va + 5 + struct.unpack_from("<i", pe.data, png_call + 1)[0]) & 0xFFFFFFFF

    # Swap strings and decoder targets between branch 1 and branch 2
    struct.pack_into("<I", pe.data, jpg_p1, va_png_str1)
    struct.pack_into("<I", pe.data, jpg_p2, va_png_str2)
    struct.pack_into("<I", pe.data, png_p1, va_jpg_str1)
    struct.pack_into("<I", pe.data, png_p2, va_jpg_str2)
    struct.pack_into("<i", pe.data, jpg_call + 1, target2 - (call1_va + 5))
    struct.pack_into("<i", pe.data, png_call + 1, target1 - (call2_va + 5))
    print(f"[OK] Swapped ImageLib::GetImage hierarchy: .png (0x{target2:08X}) -> .jpg (0x{target1:08X}) -> .gif")

def patch_anim_hook(src_path, dst_path, is_lite=False):
    pe = PEFile(src_path)

    # Always upgrade ImageLib::GetImage to .png -> .jpg -> .gif (Full & Lite)
    patch_png_jpg_hierarchy(pe)

    if is_lite:
        pe.save(dst_path)
        print(f"[DONE] PNG->JPG->GIF hierarchy applied (Lite mode) -> {dst_path}")
        return

    if pe.find_section_by_name('.anim'):
        print("[INFO] Section .anim already present in executable.")
        pe.save(dst_path)
        return

    # 1. Lookup IAT slots for zumawebploader.dll & zumawebpplayer.dll
    iat_loadimage = pe.find_iat('zumawebploader.dll', 'ZWL_LoadImage')
    iat_predraw = pe.find_iat('zumawebpplayer.dll', 'ZWP_PreDraw')
    iat_sprite_animate = pe.find_iat('zumawebpplayer.dll', 'ZWP_AnimateSprites')
    if not iat_predraw or not iat_loadimage:
        sys.exit("[ABORT] IAT slots for zumawebploader.dll / zumawebpplayer.dll not found. Run patch_imports.py first!")
    print(f"[OK] Found IAT ZWP_PreDraw=0x{iat_predraw:08X}, ZWL_LoadImage=0x{iat_loadimage:08X}, ZWP_AnimateSprites=0x{iat_sprite_animate or 0:08X}")

    # 2. Validate hook sites & BitsChanged via 100% unique AOBs
    hook_off, hook_va = _find_unique_aob(
        pe, "HoleMgr::Draw BG Hook",
        "8B 47 4C 6A 00 6A 00 50 8B CE E8 ?? ?? ?? ?? 8B 47 74 33 DB"
    )
    hook_ret_va = hook_va + 5

    _bits_off, _bits_va = _find_unique_aob(
        pe, "DDImage::BitsChanged",
        "56 8B F1 E8 ?? ?? ?? ?? 8B 46 48 85 C0 74 06 8B 08 50 FF 51 08 C7 46 48 00 00 00 00 5E C3"
    )

    _gi_off, loadimg_va = _find_unique_aob(
        pe, "ImageLib::GetImage",
        "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 "
        "81 EC 28 01 00 00 A1 ?? ?? ?? ?? 33 45 04 53 56 8B 75 08"
    )
    print(f"[OK] AOB hook_va=0x{hook_va:08X}, bits_va=0x{_bits_va:08X}, loadimg_va=0x{loadimg_va:08X}")

    # 3. Find all 'call ImageLib::GetImage' in code sections
    sites = []
    for sec in pe.sections:
        if not (sec.characteristics & 0x20) or not sec.raw_size:
            continue
        n = min(sec.virtual_size, sec.raw_size) if sec.virtual_size else sec.raw_size
        seg = bytes(pe.data[sec.raw_offset : sec.raw_offset + n])
        i = seg.find(b"\xE8")
        while i != -1:
            if i + 5 <= n:
                rel = struct.unpack_from("<i", seg, i + 1)[0]
                va = pe.image_base + sec.virtual_address + i
                if ((va + 5 + rel) & 0xFFFFFFFF) == loadimg_va:
                    sites.append((sec.raw_offset + i, va))
            i = seg.find(b"\xE8", i + 1)

    if not sites:
        sys.exit(f"[ABORT] No 'call 0x{loadimg_va:08X}' found")
    print(f"[OK] {len(sites)} GetImage call sites found")

    # 4. Construct .anim section blob (Pure RX Code)
    last_sec = max(pe.sections, key=lambda s: s.virtual_address)
    new_rva = align(last_sec.virtual_address + max(last_sec.virtual_size, last_sec.raw_size), pe.section_alignment)
    new_va = pe.image_base + new_rva

    blob = bytearray()

    # Cave PreDraw + AnimateSprites
    va_cave = new_va + len(blob)
    c = bytearray()
    c += b"\x60\x9C"                                                        # pushad; pushfd
    c += b"\x8B\x47\x4C"                                                    # mov eax,[edi+4Ch]  (DDImage*)
    c += b"\x50\x57"                                                        # push eax; push edi (Level*)
    c += b"\xA1" + struct.pack("<I", iat_predraw)                           # mov eax,[iat_predraw]
    c += b"\x85\xC0\x74\x02\xFF\xD0"                                        # test eax,eax; jz +2; call eax
    c += b"\x83\xC4\x08"                                                    # add esp,8 (cdecl)
    if iat_sprite_animate:
        c += b"\x57"                                                        # push edi (Level*)
        c += b"\xA1" + struct.pack("<I", iat_sprite_animate)               # mov eax,[iat_sprite_animate]
        c += b"\x85\xC0\x74\x02\xFF\xD0"                                    # test eax,eax; jz +2; call eax
        c += b"\x83\xC4\x04"                                                # add esp,4 (cdecl)
    c += b"\x9D\x61"                                                        # popfd; popad
    c += b"\x8B\x47\x4C\x6A\x00"                                            # original overwritten instructions
    c += b"\xE9" + struct.pack("<i", hook_ret_va - (va_cave + len(c) + 5))
    blob += c
    while len(blob) % 16:
        blob += b"\xCC"

    # Cave LoadImage: cdecl, [esp+4]=string*, [esp+8]=alpha
    va_cave2 = new_va + len(blob)
    k = bytearray()
    k += b"\xA1" + struct.pack("<I", iat_loadimage)                         # mov eax,[iat_loadimage]
    k += b"\x85\xC0"                                                        # test eax,eax
    jz2 = len(k); k += b"\x74\x00"                                          # jz orig
    k += b"\xFF\x74\x24\x08"                                                # push [esp+8]  (alpha)
    k += b"\xFF\x74\x24\x08"                                                # push [esp+8]  (string*)
    k += b"\xFF\xD0"                                                        # call eax
    k += b"\x83\xC4\x08"                                                    # add esp,8
    k += b"\x85\xC0"                                                        # test eax,eax
    k += b"\x75\x05"                                                        # jnz done (skip 5-byte jmp)
    k[jz2 + 1] = len(k) - (jz2 + 2)                                         # orig: here
    k += b"\xE9" + struct.pack("<i", loadimg_va - (va_cave2 + len(k) + 5))  # jmp original GetImage
    k += b"\xC3"                                                            # done: ret
    blob += k

    # 5. Add section .anim (0x60000020: CODE | EXECUTE | READ)
    new_sec = pe.add_section('.anim', blob, ANIM_CHARS)
    print(f"[OK] Section .anim added: RVA=0x{new_sec.virtual_address:08X}, "
          f"VSz=0x{new_sec.virtual_size:X}, Chars=0x{new_sec.characteristics:08X}")

    # 6. Patch call sites and hook site in PE data
    pe.data[hook_off:hook_off + 5] = b"\xE9" + struct.pack("<i", va_cave - (hook_va + 5))
    for off, va in sites:
        pe.data[off + 1:off + 5] = struct.pack("<i", va_cave2 - (va + 5))

    print(f"[OK] Cave PreDraw @0x{va_cave:08X}, Cave LoadImage @0x{va_cave2:08X}")
    pe.save(dst_path)
    print(f"[DONE] Anim hook successfully applied -> {dst_path}")


if __name__ == "__main__":
    is_lite = "--lite" in sys.argv
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(args) != 2:
        sys.exit("Usage: python patch_anim_hook.py <input_exe> <output_exe> [--lite]")
    try:
        patch_anim_hook(args[0], args[1], is_lite=is_lite)
    except Exception as e:
        print("\n" + "=" * 67)
        print(" [COMPATIBILITY ERROR] Failed to detect required image/anim hook sites.")
        print(f" Detail: {e}")
        print("=" * 67)
        sys.exit(1)
