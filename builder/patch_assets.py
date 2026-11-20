import os
import sys
import json
import re
import shutil
import numpy as np
from PIL import Image

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
TABLES_PATH = os.path.join(SCRIPT_DIR, 'color_tables.json')


def get_patch_media_dir():
    """Returns the Patch-Only media/images directory, falling back across layout variants."""
    for parts in (('patch-only', 'images'), ('patch-only', 'media'), ('images',), ('media',)):
        cand = os.path.join(SCRIPT_DIR, '..', 'assets', *parts)
        if os.path.isdir(cand):
            return cand
    return os.path.join(SCRIPT_DIR, '..', 'assets', 'patch-only', 'images')

_ATTR_RE = re.compile(r'(\w+)=("[^"]*"|[^\s/>]+)')

def _image_attrs(text, image_id):
    m = re.search(r'<Image\s+id="%s"([^>]*)>' % re.escape(image_id), text)
    if not m:
        return None
    return {k: v.strip('"') for k, v in _ATTR_RE.findall(m.group(1))}

def _fmt_ball(id_, path, alphagrid, rows, alias=None):
    s = f'<Image id="{id_}"\t\t\t\t\t\tpath="{path}" alphagrid="{alphagrid}" rows={rows}'
    if alias:
        s += f' alias="{alias}"'
    return s + ' />'

# (extra color, source vanilla color) - single source of truth
EXTRA_COLOR_SOURCES = [('ORANGE','BLUE'), ('NAVY','YELLOW'), ('CYAN','RED'),
                       ('BLACK','GREEN'), ('CREAM','WHITE'), ('BROWN','BLACK')]

POPCAP_IMG_EXTS = ('.jpg', '.png', '.gif')

def resolve_image_file(img_dir, base_name):
    """Finds the actual image file in img_dir following PopCap's extension priority (.jpg -> .png -> .gif)."""
    if not os.path.isdir(img_dir) or not base_name:
        return None
    root, ext = os.path.splitext(base_name)
    if ext:
        p = os.path.join(img_dir, base_name)
        return p if os.path.isfile(p) else None
    for cand_ext in POPCAP_IMG_EXTS:
        for name_variant in (root, root.lower()):
            p = os.path.join(img_dir, name_variant + cand_ext)
            if os.path.isfile(p):
                return p
    target_lower = {root.lower() + e for e in POPCAP_IMG_EXTS}
    try:
        for f in os.listdir(img_dir):
            if f.lower() in target_lower:
                return os.path.join(img_dir, f)
    except Exception:
        pass
    return None

def detect_dynamic_ball_rows(img_dir, ball_path_attr, alphagrid_attr, fallback_rows):
    """Dynamically computes sprite sheet row count from actual image and alphagrid dimensions."""
    img_file = resolve_image_file(img_dir, ball_path_attr)
    if not img_file:
        return str(fallback_rows)
    try:
        with Image.open(img_file) as im:
            img_w, img_h = im.size
        frame_h = img_w
        if alphagrid_attr:
            alpha_file = resolve_image_file(img_dir, alphagrid_attr)
            if alpha_file:
                with Image.open(alpha_file) as im_a:
                    _, alpha_h = im_a.size
                    if alpha_h > 0:
                        frame_h = alpha_h
        if frame_h > 0 and img_h >= frame_h:
            if img_h % frame_h != 0:
                print(f"  [WARN] {os.path.basename(img_file)} height ({img_h}) is not a multiple of frame height ({frame_h})!")
            return str(img_h // frame_h)
    except Exception as e:
        print(f"  [WARN] Failed to inspect dimensions of {img_file}: {e}")
    return str(fallback_rows)



def load_tables():
    if os.path.exists(TABLES_PATH):
        with open(TABLES_PATH, 'r', encoding='utf-8') as f:
            return json.load(f)
    return {}

def clean_modules_bak(zuma_dir):
    """
    Ensures modules/bak contains strictly Zuma.exe (and .orig / .base.exe).
    Removes any asset backups (baDotz.gif, resources.xml, etc.) to maintain
    a pristine single-binary backup architecture.
    """
    bak_dir = os.path.join(zuma_dir, 'modules', 'bak')
    if not os.path.isdir(bak_dir):
        return

    allowed_exts = {'.exe', '.orig', '.base'}
    for f in os.listdir(bak_dir):
        p = os.path.join(bak_dir, f)
        if os.path.isfile(p):
            lower = f.lower()
            if not any(lower.endswith(ext) or ext in lower for ext in allowed_exts):
                try:
                    os.remove(p)
                    print(f"  [CLEANUP] Removed legacy backup from modules/bak: {f}")
                except Exception as e:
                    print(f"  [WARN] Could not remove {f} from modules/bak: {e}")

def transform_fallback_affine(rgb_arr, dst_color):
    # Dynamic affine fallback if a color is not in table
    r, g, b = rgb_arr[..., 0].astype(float), rgb_arr[..., 1].astype(float), rgb_arr[..., 2].astype(float)
    if dst_color == 'Orange':
        ro = np.clip(0.9202 * r + 1.0647 * g + 0.5275 * b, 0, 255)
        go = np.clip(0.7240 * g, 0, 255)
        bo = np.clip(0.5802 * r, 0, 255)
    elif dst_color == 'Navy':
        ro = np.clip(0.1927 * r - 0.1730 * g + 0.2830 * b - 0.0965, 0, 255)
        go = np.clip(0.8909 * r - 0.8568 * g + 1.4533 * b - 19.8374, 0, 255)
        bo = np.clip(1.2832 * r - 1.1449 * g + 1.2608 * b + 2.0065, 0, 255)
    elif dst_color == 'Cyan':
        ro = np.clip(0.9250 * g, 0, 255)
        go = np.clip(0.8937 * r, 0, 255)
        bo = np.clip(1.1964 * r - 0.1120 * g - 0.0697 * b, 0, 255)
    elif dst_color == 'Black':
        gray = np.clip(1.85 * r - 0.15 * g - 0.65 * b, 0, 255)
        ro, go, bo = gray, gray, gray
    elif dst_color == 'Cream':
        ro = np.clip(1.8323 * r - 0.8496 * g + 0.0252 * b - 3.4022, 0, 255)
        go = np.clip(2.8938 * r - 1.9396 * g + 0.0678 * b - 6.0122, 0, 255)
        bo = np.clip(0.7056 * r + 0.3436 * g - 0.3086 * b + 0.9749, 0, 255)
    elif dst_color == 'Brown':
        lum = 0.299 * r + 0.587 * g + 0.114 * b
        mask_low = lum <= 137.0
        ro = np.where(mask_low, 1.314 * lum, 180.0 + ((lum - 137.0) / (255.0 - 137.0)) * (246.0 - 180.0))
        go = np.where(mask_low, 0.918 * lum, 126.0 + ((lum - 137.0) / (255.0 - 137.0)) * (239.0 - 126.0))
        bo = np.where(mask_low, 0.563 * lum, 78.0  + ((lum - 137.0) / (255.0 - 137.0)) * (233.0 - 78.0))
        ro = np.clip(np.round(ro), 0, 255)
        go = np.clip(np.round(go), 0, 255)
        bo = np.clip(np.round(bo), 0, 255)
    else:
        ro, go, bo = r, g, b
    return np.round(np.stack([ro, go, bo], axis=-1)).astype(np.uint8)

def patch_images(zuma_dir, tables, is_lite=False, sphere_mode='official'):
    img_dir = os.path.join(zuma_dir, 'images')
    if not os.path.isdir(img_dir):
        print(f"[WARN] Images directory not found: {img_dir}")
        return

    # Clean legacy .bak files if present in images/
    for f in os.listdir(img_dir):
        if f.lower().endswith('.bak'):
            try:
                os.remove(os.path.join(img_dir, f))
            except Exception:
                pass

    # 1. Process baDotz.gif (Ensures baDotz.gif is ALWAYS vanilla 6 dots: 6*h x h)
    dotz_path = os.path.join(img_dir, 'baDotz.gif')
    dotz_extra_path = os.path.join(img_dir, 'baDotz_extra.gif')

    if os.path.exists(dotz_path):
        im_dotz = Image.open(dotz_path)
        w, h = im_dotz.size
        w_dot = h

        # If baDotz.gif was previously extended to 11 dots, crop back to pristine 6 dots
        if w == 11 * h or (w % 11 == 0 and w // 11 == h and w > 6 * h):
            im_6 = im_dotz.crop((0, 0, 6 * w_dot, h))
            trans = im_dotz.info.get('transparency')
            im_6.save(dotz_path, format='GIF', transparency=trans)
            im_dotz = Image.open(dotz_path)
            w, h = im_dotz.size
            print(f"  [RESTORE] Restored baDotz.gif to native 6-dot resolution ({w}x{h})")

        # In Full Edition, generate baDotz_extra.gif (12 dots) purely via mathematics
        if not is_lite:
            im_rgba = im_dotz.convert('RGBA')
            arr_c = np.array(im_rgba)
            dot_map_keys = [
                (0, 'baDotz_Dot1_to_Dot7_Orange', 'Orange'),
                (1, 'baDotz_Dot2_to_Dot8_Navy', 'Navy'),
                (2, 'baDotz_Dot3_to_Dot9_Cyan', 'Cyan'),
                (3, 'baDotz_Dot4_to_Dot10_Black', 'Black'),
                (5, 'baDotz_Dot6_to_Dot11_Cream', 'Cream'),
                (4, 'baDotz_Dot5_to_Dot12_Brown', 'Brown')
            ]
            new_dots = []
            for s_idx, tbl_key, dst_col in dot_map_keys:
                s_slice = arr_c[:, s_idx*w_dot : (s_idx+1)*w_dot, :3]
                lut = tables.get(tbl_key, {})
                lut_keys = []
                lut_vals = []
                for k_str, v_val in lut.items():
                    parts = [int(x) for x in k_str.split(',')]
                    lut_keys.append(parts)
                    lut_vals.append(v_val)
                lut_keys_arr = np.array(lut_keys) if lut_keys else None

                out_dot = np.zeros_like(s_slice)
                for y in range(h):
                    for x in range(w_dot):
                        st = s_slice[y, x]
                        sk = f"{st[0]},{st[1]},{st[2]}"
                        if sk in lut:
                            out_dot[y, x] = lut[sk]
                        elif lut_keys_arr is not None and len(lut_keys_arr) > 0:
                            dists = np.sum((lut_keys_arr - st.astype(int))**2, axis=1)
                            best_idx = np.argmin(dists)
                            if dists[best_idx] <= 2500:
                                out_dot[y, x] = lut_vals[best_idx]
                            else:
                                out_dot[y, x] = transform_fallback_affine(st[None, :], dst_col)[0]
                        else:
                            out_dot[y, x] = transform_fallback_affine(st[None, :], dst_col)[0]
                new_dots.append(out_dot)

            dotz_new_rgb = np.hstack([arr_c[:, :6*w_dot, :3]] + new_dots)
            dotz_new_rgba = np.dstack([dotz_new_rgb, np.full((h, w_dot * 12), 255, dtype=np.uint8)])
            out_im = Image.fromarray(dotz_new_rgba, mode='RGBA')
            out_gif = out_im.convert('P', palette=Image.ADAPTIVE, colors=256, dither=Image.Dither.NONE)
            out_gif.save(dotz_extra_path, format='GIF')
            print(f"  [OK] Generated baDotz_extra.gif ({w_dot*12}x{h}, 12 dots, clean no-dither)")

    # 2. In Full Edition, generate 36 extra color files (Orange, Navy, Cyan, Black, Cream, Brown)
    if not is_lite:
        pairs = [(src.capitalize(), col.capitalize()) for col, src in EXTRA_COLOR_SOURCES]
        types = ['Accuracy', 'Backwards', 'Ball', 'Bomb', 'Light', 'Slow']
        src_media = get_patch_media_dir()

        print(f"[ASSET] Patching extra color images into: {img_dir}")
        for src_col, dst_col in pairs:
            for t in types:
                target_base = f'ba{t}{dst_col}'

                # Sphere asset selection: official handcrafted GIF vs legacy algorithmic GIF
                if t == 'Ball':
                    # Clean up any leftover JPG/PNG balls so PopCap loads the GIF
                    for cand_ext in ('.jpg', '.png'):
                        custom_ball = os.path.join(img_dir, target_base + cand_ext)
                        if os.path.isfile(custom_ball):
                            try:
                                os.remove(custom_ball)
                                print(f"  [CLEANUP] Removed {os.path.basename(custom_ball)}")
                            except Exception:
                                pass

                    if sphere_mode == 'official':
                        custom_src = None
                        if os.path.isdir(src_media):
                            for cand_ext in POPCAP_IMG_EXTS:
                                cand_path = os.path.join(src_media, target_base + cand_ext)
                                if os.path.isfile(cand_path):
                                    custom_src = cand_path
                                    break
                        if custom_src:
                            dst_file = os.path.join(img_dir, os.path.basename(custom_src))
                            shutil.copyfile(custom_src, dst_file)
                            with Image.open(custom_src) as im_c:
                                w, h = im_c.size
                            print(f"  [OK] {os.path.basename(custom_src)} ({w}x{h}, official handcrafted asset deployed)")
                            continue

                src_name = f'ba{t}{src_col}.gif'
                dst_name = f'ba{t}{dst_col}.gif'
                src_path = os.path.join(img_dir, src_name)
                dst_path = os.path.join(img_dir, dst_name)
                
                if not os.path.exists(src_path):
                    continue
                    
                im_s = Image.open(src_path)
                w, h = im_s.size
                
                table_key = f'ba{t}_{src_col}_to_{dst_col}'
                lut = tables.get(table_key, {})
                pal_s = np.array(im_s.getpalette()).reshape(-1, 3)
                new_pal = pal_s.copy()

                if t == 'Ball':
                    # Legacy sphere: Method B (Quadratic Luminance Tint Model)
                    if dst_col == 'Brown':
                        for idx in range(len(pal_s)):
                            if idx == 255 or np.all(pal_s[idx] < 2):
                                new_pal[idx] = [0, 0, 0]
                            else:
                                k = pal_s[idx, 0]
                                new_pal[idx] = transform_fallback_affine(np.array([[k, k, k]]), 'Brown')[0]
                    else:
                        for idx in range(len(pal_s)):
                            sk = f"{pal_s[idx, 0]},{pal_s[idx, 1]},{pal_s[idx, 2]}"
                            if sk in lut:
                                new_pal[idx] = lut[sk]
                            else:
                                single_rgb = pal_s[idx:idx+1, :]
                                new_pal[idx] = transform_fallback_affine(single_rgb, dst_col)[0]
                            
                    im_gen = im_s.copy()
                    im_gen.putpalette(new_pal.flatten().tolist())
                    trans_val = im_s.info.get('transparency')
                    if trans_val is not None:
                        im_gen.save(dst_path, format='GIF', transparency=trans_val)
                    else:
                        im_gen.save(dst_path, format='GIF')
                    print(f"  [OK] {dst_name} ({w}x{h}, legacy algorithmic generation)")
                else:
                    # Powerup sprites: protect transparent colorkey background (bg_idx)
                    # For Brown, derive from Black reference via pure mathematical quadratic tint
                    bg_idx = np.array(im_s)[0, 0]
                    if dst_col == 'Brown':
                        for idx in range(len(pal_s)):
                            if idx == bg_idx or (pal_s[idx, 0] == 0 and pal_s[idx, 1] == 0 and pal_s[idx, 2] == 0):
                                new_pal[idx] = [0, 0, 0]
                            else:
                                k = pal_s[idx, 0]
                                new_pal[idx] = transform_fallback_affine(np.array([[k, k, k]]), 'Brown')[0]
                    else:
                        lut_keys = []
                        lut_vals = []
                        for k_str, v_val in lut.items():
                            parts = [int(x) for x in k_str.split(',')]
                            lut_keys.append(parts)
                            lut_vals.append(v_val)
                        lut_keys_arr = np.array(lut_keys) if lut_keys else None

                        for idx in range(len(pal_s)):
                            if idx == bg_idx:
                                continue  # Keep transparent colorkey background intact
                            c = pal_s[idx]
                            sk = f"{c[0]},{c[1]},{c[2]}"
                            if sk in lut:
                                new_pal[idx] = lut[sk]
                            elif lut_keys_arr is not None and len(lut_keys_arr) > 0:
                                dists = np.sum((lut_keys_arr - c.astype(int))**2, axis=1)
                                best_idx = np.argmin(dists)
                                if dists[best_idx] <= 2500:
                                    new_pal[idx] = lut_vals[best_idx]
                                else:
                                    new_pal[idx] = transform_fallback_affine(c[None, :], dst_col)[0]
                            else:
                                new_pal[idx] = transform_fallback_affine(c[None, :], dst_col)[0]
                            
                    im_gen = im_s.copy()
                    im_gen.putpalette(new_pal.flatten().tolist())
                    trans_val = im_s.info.get('transparency')
                    if trans_val is not None:
                        im_gen.save(dst_path, format='GIF', transparency=trans_val)
                    else:
                        im_gen.save(dst_path, format='GIF', transparency=int(bg_idx))
                    print(f"  [OK] {dst_name} ({w}x{h})")


def patch_resources_file(zuma_dir, is_lite=False):
    """
    Maintains dual-manifest architecture:
    - properties/resources.xml: STRICTLY vanilla 6 colors (baDotz, cols=6).
    - properties/resources_extra.xml: 11 colors (baDotz_extra, cols=11).
    """
    p_res = os.path.join(zuma_dir, 'properties', 'resources.xml')
    if not os.path.isfile(p_res):
        print(f"[WARN] resources.xml not found at: {p_res}")
        return

    with open(p_res, 'r', encoding='utf-8', errors='ignore') as f:
        text = f.read()

    # Extract attributes of vanilla ball sources
    white = _image_attrs(text, 'WHITE_BALL')
    src_attrs = {src: _image_attrs(text, f'{src}_BALL') for _, src in EXTRA_COLOR_SOURCES}
    if not white or 'rows' not in white or 'alphagrid' not in white or any(not src_attrs[src] or 'rows' not in src_attrs[src] or 'alphagrid' not in src_attrs[src] for _, src in EXTRA_COLOR_SOURCES):
        print("[ERROR] Missing WHITE_BALL or source ball attributes (rows/alphagrid) in resources.xml!")
        return

    # Sanity check: verify image height % rows == 0
    img_dir = os.path.join(zuma_dir, 'images')
    if os.path.isdir(img_dir):
        check_items = [('White', 'baBallWhite', white['alphagrid'], int(white['rows']))] + [
            (col.capitalize(), f'baBall{col.capitalize()}', src_attrs[src]['alphagrid'],
             int(detect_dynamic_ball_rows(img_dir, f'baBall{col.capitalize()}', src_attrs[src]['alphagrid'], src_attrs[src]['rows'])))
            for col, src in EXTRA_COLOR_SOURCES
        ]
        for col_name, ball_base, alpha_attr, r_val in check_items:
            img_file = resolve_image_file(img_dir, ball_base)
            if img_file and os.path.isfile(img_file):
                try:
                    with Image.open(img_file) as im_chk:
                        _, chk_h = im_chk.size
                        if r_val > 0 and chk_h % r_val != 0:
                            print(f"[WARN] Sanity check: {img_file} height {chk_h} is not divisible by rows {r_val}")
                except Exception:
                    pass

    # Clean resources.xml so that it is strictly 6 colors
    balls_pat = r'<Image\s+id="WHITE_BALL"[^>]*>.*?</Image>|<Image\s+id="WHITE_BALL"[^>]*/>(?:\s*<Image\s+id="(?:ORANGE|NAVY|CYAN|BLACK|CREAM|BROWN)_BALL"[^>]*/>)+'
    vanilla_white_ball = _fmt_ball('WHITE_BALL', white['path'], white['alphagrid'], white['rows'], 'BALL_END')
    text_clean = re.sub(balls_pat, lambda m: vanilla_white_ball, text, flags=re.S)

    # Remove extra powerup tags: ORANGE_, NAVY_, CYAN_, BLACK_, CREAM_, BROWN_
    text_clean = re.sub(r'\s*<Image\s+id="(?:ORANGE|NAVY|CYAN|BLACK|CREAM|BROWN)_[^>]*/>', '', text_clean)

    # Ensure NEXT_BALL is baDotz cols=6 in vanilla manifest
    text_clean = re.sub(r'<Image\s+id="NEXT_BALL"[^>]*/>', '<Image id="NEXT_BALL"\t\t\t\t\t\tpath="baDotz" cols=6 />', text_clean)

    # Register DIALOG_BUTTON_LOCKED under Register Resources
    if 'DIALOG_BUTTON_LOCKED' not in text_clean:
        def insert_locked_button(m):
            return m.group(0) + '\n<Image id="DIALOG_BUTTON_LOCKED"\t\tpath="DialogButtonLocked" />'
        text_clean = re.sub(r'<Image\s+id="DIALOG_BUTTON"\s+path="Dialogbutton"\s*/>', insert_locked_button, text_clean)

    # Register ADVTEMPLE5 and ADVDOOR5 under AdventureScreen
    if 'ADVTEMPLE5' in text_clean:
        m_t5 = re.search(r'<Image\s+id="ADVTEMPLE5"[^>]*/>', text_clean)
        if m_t5 and 'alphaimage=' not in m_t5.group(0):
            text_clean = re.sub(r'(<Image\s+id="ADVTEMPLE5"[^/]*)(/>)', r'\g<1>alphaimage="_advtemple5" \g<2>', text_clean)
    else:
        def insert_temple5(m):
            return m.group(0) + '\n<Image id="ADVTEMPLE5"\t\t\t\t\tpath="advtemple5" alphaimage="_advtemple5" />'
        text_clean = re.sub(r'<Image\s+id="ADVTEMPLE4"[^>]*/>', insert_temple5, text_clean)

    if 'ADVDOOR5' not in text_clean:
        def insert_door5(m):
            return m.group(0) + '\n<Image id="ADVDOOR5"\t\t\t\t\tpath="advdoor5" cols="3" />'
        text_clean = re.sub(r'<Image\s+id="ADVDOOR4C"[^>]*/>', insert_door5, text_clean)

    # Register HELP_FRONT_DEV, HELP_BACK_DEV, TUT_MOUSE_M, and TUT_TEMPLE5
    if 'HELP_FRONT_DEV' not in text_clean:
        def insert_help_dev(m):
            return (
                m.group(0) + '\n'
                '<Image id="HELP_FRONT_DEV"\t\t\t\t\tpath="helpfront_dev" />\n'
                '<Image id="HELP_BACK_DEV"\t\t\t\t\tpath="helpback_dev" />\n'
                '<Image id="TUT_MOUSE_M"\t\t\t\t\t\tpath="tut_mouse_m" cols="2" />\n'
                '<Image id="TUT_TEMPLE5"\t\t\t\t\tpath="advtemple5_tut" />'
            )
        text_clean = re.sub(r'<Image\s+id="HELP_BACK"[^>]*/>', insert_help_dev, text_clean)

    # Clean up any obsolete TUT_TITLE and TUT_BALL entries from resources.xml
    text_clean = re.sub(r'[ \t]*<Image\s+id="TUT_(?:TITLE|BALL)_[^>]*/>\r?\n?', '', text_clean)
    if 'cols=2' in text_clean:
        text_clean = text_clean.replace('cols=2', 'cols="2"')

    # IMPORTANT: DO NOT modify or overwrite properties/resources.xml!
    # resources.xml is the game's pristine vanilla manifest and must remain 100% untouched.
    # All extensions and additions are strictly written to properties/resources_extra.xml.

    # In Full Edition, generate 12-color properties/resources_extra.xml
    if not is_lite:
        extra_ball_lines = [_fmt_ball('WHITE_BALL', white['path'], white['alphagrid'], white['rows'])]
        for col, src in EXTRA_COLOR_SOURCES:
            ball_path = f'baBall{col.capitalize()}'
            dyn_rows = detect_dynamic_ball_rows(img_dir, ball_path, src_attrs[src]['alphagrid'], src_attrs[src]['rows'])
            extra_ball_lines.append(
                _fmt_ball(f'{col}_BALL', ball_path,
                          src_attrs[src]['alphagrid'], dyn_rows,
                          'BALL_END' if col == 'BROWN' else None)
            )
        extra_balls = '\n'.join(extra_ball_lines)
        text_extra = re.sub(r'<Image\s+id="WHITE_BALL"[^>]*alias="BALL_END"[^>]*/>', lambda m: extra_balls, text_clean)
        text_extra = re.sub(r'<Image\s+id="NEXT_BALL"[^>]*/>', '<Image id="NEXT_BALL"\t\t\t\t\t\tpath="baDotz_extra" cols=12 />', text_extra)

        sections = [
            ('WHITE_ACCURACY', 'ACCURACY', 'baAccuracy', '_ballalpha'),
            ('WHITE_BACKWARDS', 'BACKWARDS', 'baBackwards', '_ballalpha'),
            ('WHITE_SLOW', 'SLOW', 'baSlow', '_ballalpha'),
            ('WHITE_BOMB', 'BOMB', 'baBomb', '_baBomb'),
            ('WHITE_LIGHT', 'LIGHT', 'baLight', '_baLight')
        ]
        colors = [col for col, _ in EXTRA_COLOR_SOURCES]
        for anchor, type_name, def_prefix, def_alpha in sections:
            attrs = _image_attrs(text, anchor)
            if attrs and attrs.get('path', '').endswith('White'):
                path_prefix = attrs['path'][:-5]
                alpha_name = attrs.get('alphaimage') or attrs.get('alphagrid') or def_alpha
            else:
                if not attrs or not attrs.get('path', '').endswith('White'):
                    print(f"[WARN] Failed to read valid attributes for {anchor}, falling back to defaults ({def_prefix}, {def_alpha}).")
                path_prefix = def_prefix
                alpha_name = def_alpha

            inserted = ['\\g<0>']
            for col in colors:
                line = f'<Image id="{col}_{type_name}"\t\t\t\t\tpath="{path_prefix}{col.capitalize()}" alphaimage="{alpha_name}" />'
                inserted.append(line)
            pattern = rf'<Image\s+id="{anchor}"[^>]*/>'
            text_extra = re.sub(pattern, '\n'.join(inserted), text_extra)

        p_extra = os.path.join(zuma_dir, 'properties', 'resources_extra.xml')
        with open(p_extra, 'w', encoding='utf-8', newline='\r\n') as f:
            f.write(text_extra)
        print("  [OK] resources_extra.xml generated with 12-color support (baDotz_extra, cols=12).")

        # Clean up legacy resource_extra.xml if present
        legacy_extra = os.path.join(zuma_dir, 'properties', 'resource_extra.xml')
        if os.path.isfile(legacy_extra):
            try:
                os.remove(legacy_extra)
            except Exception:
                pass
    else:
        # In Lite Edition, write clean 6-color manifest with DialogButtonLocked, Temple 5, DevHelp to resources_extra.xml
        p_extra = os.path.join(zuma_dir, 'properties', 'resources_extra.xml')
        with open(p_extra, 'w', encoding='utf-8', newline='\r\n') as f:
            f.write(text_clean)
        print("  [OK] resources_extra.xml generated for Lite Edition (6 colors, DialogButtonLocked, Temple5, DevHelp).")


def patch_dialog_button(zuma_dir, tables):
    img_dir = os.path.join(zuma_dir, 'images')
    if not os.path.isdir(img_dir):
        return

    jpg_path = os.path.join(img_dir, 'DialogButton.jpg')
    gif_path = os.path.join(img_dir, '_Dialogbutton.gif')
    locked_jpg = os.path.join(img_dir, 'DialogButtonLocked.jpg')
    locked_gif = os.path.join(img_dir, '_Dialogbuttonlocked.gif')

    # Restore vanilla DialogButton.jpg and _Dialogbutton.gif if .bak exists
    bak_jpg = jpg_path + '.bak'
    if os.path.exists(bak_jpg):
        shutil.copyfile(bak_jpg, jpg_path)
        try:
            os.remove(bak_jpg)
        except Exception:
            pass

    bak_gif = gif_path + '.bak'
    if os.path.exists(bak_gif):
        shutil.copyfile(bak_gif, gif_path)
        try:
            os.remove(bak_gif)
        except Exception:
            pass

    # Always generate DialogButtonLocked.jpg from DialogButton.jpg
    if os.path.exists(jpg_path):
        im_src = Image.open(jpg_path).convert('RGB')
        arr_s = np.array(im_src)
        h, w, _ = arr_s.shape
        lut = tables.get('DialogButton_to_Locked', {})
        arr_out = np.zeros_like(arr_s)

        for y in range(h):
            for x in range(w):
                sk = f"{arr_s[y, x, 0]},{arr_s[y, x, 1]},{arr_s[y, x, 2]}"
                if sk in lut:
                    arr_out[y, x] = lut[sk]
                else:
                    gray = int(np.clip(0.299 * arr_s[y, x, 0] + 0.587 * arr_s[y, x, 1] + 0.114 * arr_s[y, x, 2], 0, 255))
                    arr_out[y, x] = [gray, gray, gray]

        im_locked = Image.fromarray(arr_out)
        im_locked.save(locked_jpg, format='JPEG', quality=95)
        print("  [OK] Generated DialogButtonLocked.jpg (grayscale disabled style)")

    if os.path.exists(gif_path) and not os.path.exists(locked_gif):
        shutil.copyfile(gif_path, locked_gif)
        print("  [OK] Copied _Dialogbuttonlocked.gif mask")


def patch_temple5_media(zuma_dir):
    src_media = get_patch_media_dir()
    if not os.path.isdir(src_media):
        return
    img_dir = os.path.join(zuma_dir, 'images')
    if not os.path.isdir(img_dir):
        return

    t5_jpg = os.path.join(src_media, 'advtemple5.jpg')
    dst_t5 = os.path.join(img_dir, 'advtemple5.jpg')
    if os.path.exists(t5_jpg):
        shutil.copyfile(t5_jpg, dst_t5)
        print("  [OK] Copied advtemple5.jpg (330x99) to images/")

    t5_mask = os.path.join(src_media, '_advtemple5.gif')
    dst_mask = os.path.join(img_dir, '_advtemple5.gif')
    if os.path.exists(t5_mask):
        shutil.copyfile(t5_mask, dst_mask)
        print("  [OK] Copied _advtemple5.gif (330x99) to images/")

    d5_jpg = os.path.join(src_media, 'advdoor5.jpg')
    dst_d5 = os.path.join(img_dir, 'advdoor5.jpg')
    if os.path.exists(d5_jpg):
        shutil.copyfile(d5_jpg, dst_d5)
        print("  [OK] Copied advdoor5.jpg (192x50, 3-frame cel) to images/")


def patch_dev_media(zuma_dir):
    src_media = get_patch_media_dir()
    if not os.path.isdir(src_media):
        return
    img_dir = os.path.join(zuma_dir, 'images')
    if not os.path.isdir(img_dir):
        return

    print(f"[ASSET] Patching DevTester HelpScreen media into: {img_dir}")

    # 1. helpfront_dev.jpg (normalized to 640x480) & _helpfront_dev.gif
    hf_jpg = os.path.join(src_media, 'helpfront_dev.jpg')
    dst_hf = os.path.join(img_dir, 'helpfront_dev.jpg')
    if os.path.exists(hf_jpg):
        im = Image.open(hf_jpg)
        if im.width != 640 or im.height != 480:
            im = im.crop((0, 0, 640, 480))
            im.save(dst_hf, format='JPEG', quality=95)
            print("  [OK] Normalized and saved helpfront_dev.jpg (640x480) to images/")
        else:
            shutil.copyfile(hf_jpg, dst_hf)
            print("  [OK] Copied helpfront_dev.jpg to images/")

    hf_gif = os.path.join(src_media, '_helpfront_dev.gif')
    if os.path.exists(hf_gif):
        shutil.copyfile(hf_gif, os.path.join(img_dir, '_helpfront_dev.gif'))
        print("  [OK] Copied _helpfront_dev.gif to images/")

    # 2. helpback_dev.jpg (normalized to 618x363)
    hb_jpg = os.path.join(src_media, 'helpback_dev.jpg')
    dst_hb = os.path.join(img_dir, 'helpback_dev.jpg')
    if os.path.exists(hb_jpg):
        im = Image.open(hb_jpg)
        if im.width != 618 or im.height != 363:
            im = im.crop((0, 0, 618, 363))
            im.save(dst_hb, format='JPEG', quality=95)
            print("  [OK] Normalized and saved helpback_dev.jpg (618x363) to images/")
        else:
            shutil.copyfile(hb_jpg, dst_hb)
            print("  [OK] Copied helpback_dev.jpg to images/")

    # 3. tut_mouse_m.jpg (40x29) & tut_mouse_m_.jpg
    mm_jpg = os.path.join(src_media, 'tut_mouse_m.jpg')
    if os.path.exists(mm_jpg):
        shutil.copyfile(mm_jpg, os.path.join(img_dir, 'tut_mouse_m.jpg'))
        print("  [OK] Copied tut_mouse_m.jpg to images/")

    mr_mask = os.path.join(img_dir, 'tut_mouse_r_.jpg')
    dst_mm_mask = os.path.join(img_dir, 'tut_mouse_m_.jpg')
    if os.path.exists(mr_mask):
        shutil.copyfile(mr_mask, dst_mm_mask)
        print("  [OK] Created tut_mouse_m_.jpg from tut_mouse_r_.jpg")

    # 4. advtemple5_tut.jpg (190x75) preview of Stage 13
    src_temple = os.path.join(img_dir, 'advtemple5.jpg')
    src_door = os.path.join(img_dir, 'advdoor5.jpg')
    dst_tut_temple = os.path.join(img_dir, 'advtemple5_tut.jpg')
    if os.path.exists(src_temple) and os.path.exists(src_door):
        from PIL import ImageFilter
        temple = Image.open(src_temple).convert('RGB')
        door = Image.open(src_door).convert('RGB')
        frame1 = door.crop((64, 0, 128, 50))
        comp = temple.copy()
        comp.paste(frame1, (165, 28))
        glow_layer = Image.new('RGBA', comp.size, (0, 0, 0, 0))
        bloom = Image.new('RGBA', (140, 90), (0, 255, 120, 160))
        glow_layer.paste(bloom, (197 - 70, 53 - 45))
        glow_layer = glow_layer.filter(ImageFilter.GaussianBlur(15))
        comp_final = Image.alpha_composite(comp.convert('RGBA'), glow_layer)
        comp_final.paste(frame1.convert('RGBA'), (165, 28))
        crop_x1 = 197 - 110
        crop_x2 = 197 + 110
        cropped = comp_final.crop((crop_x1, 0, crop_x2, 99))
        resized = cropped.resize((190, 75), Image.Resampling.LANCZOS)
        resized.convert('RGB').save(dst_tut_temple, format='JPEG', quality=95)
        print("  [OK] Generated and saved advtemple5_tut.jpg (190x75) to images/")


def patch_outscreen_media(zuma_dir):
    src_media = get_patch_media_dir()
    if not os.path.isdir(src_media):
        return
    img_dir = os.path.join(zuma_dir, 'images')
    if not os.path.isdir(img_dir):
        return
    out_jpg = os.path.join(src_media, 'outscreen.jpg')
    dst_out = os.path.join(img_dir, 'outscreen.jpg')
    if os.path.exists(out_jpg):
        shutil.copyfile(out_jpg, dst_out)
        print("  [OK] Copied outscreen.jpg (160x160) to images/")


LAYOUT_XML_TEMPLATE = """<?xml version="1.0" encoding="utf-8"?>
<!--
  =============================================================================
  ZuCompleluxe UI Layout Configuration (properties/layout.xml)
  =============================================================================

  COORDINATE SYSTEM & RESOLUTION ADAPTATION:
  All coordinates (x, y, w, h) are defined in canonical PopCap 640x480 space.
  The engine (zumareshandler.dll and zumatestingkit.dll) dynamically adapts and
  scales every coordinate to match ANY aspect ratio (4:3, 3:2, 16:9, 16:10, 21:9)
  with sub-pixel precision:
    scale = min(TARGET_W / 640, TARGET_H / 480)
    cw = 640 * scale, ch = 480 * scale
    xo = (TARGET_W - cw) / 2, yo = (TARGET_H - ch) / 2

  All UI elements, dialog boxes, and menus automatically remain perfectly centered
  and proportioned without hardcoded drift or overlapping.

  ADVENTURE MAP DOORS (doorX, doorY vs. frogX, frogY):
  Each temple door in the Adventure Map contains two separate pairs of coordinates:
    - doorX, doorY: The top-left pixel position where the door entrance graphic
                    (IMAGE_DOOR_... / IMAGE_ADVDOOR5) is rendered onto the temple wall.
    - frogX, frogY: The waypoint destination where the golden frog player marker
                    sits/stands on the road path in front of that door.
  (NOTE: Legacy attributes x1/y1 and x2/y2 are also fully supported for backwards
   compatibility: x1=doorX, y1=doorY, x2=frogX, y2=frogY).
-->
<Layout>
    <!-- ===================================================================== -->
    <!-- 1. Adventure Map Temples Background Graphics                          -->
    <!-- ===================================================================== -->
    <AdventureTemples>
        <Temple1 x="0" y="188" />
        <Temple2 x="0" y="112" />
        <Temple2V x="0" y="112" />
        <Temple3 x="395" y="125" />
        <Temple3V x="395" y="125" />
        <Temple4 x="174" y="1" />
        <!-- Secret Temple 5: The Void (Stage 13) -->
        <Temple5 x="126" y="148" />
        <Middle x="0" y="72" />
    </AdventureTemples>

    <!-- ===================================================================== -->
    <!-- 2. Adventure Map Doors (id: 0..12)                                    -->
    <!-- ===================================================================== -->
    <AdventureDoors>
        <!-- Temple 1 Doors (Quetzalcoatl: Stages 1..3) -->
        <Door id="0" doorX="226" doorY="300" frogX="256" frogY="361" />
        <Door id="1" doorX="296" doorY="270" frogX="327" frogY="364" />
        <Door id="2" doorX="366" doorY="300" frogX="398" frogY="360" />

        <!-- Temple 2 Doors (Popocatepetl: Stages 4..6) -->
        <Door id="3" doorX="0"   doorY="164" frogX="56"  frogY="218" />
        <Door id="4" doorX="69"  doorY="159" frogX="116" frogY="201" />
        <Door id="5" doorX="120" doorY="155" frogX="167" frogY="188" />

        <!-- Temple 3 Doors (Centeotl: Stages 7..9) -->
        <Door id="6" doorX="452" doorY="154" frogX="462" frogY="188" />
        <Door id="7" doorX="509" doorY="154" frogX="521" frogY="192" />
        <Door id="8" doorX="568" doorY="154" frogX="584" frogY="196" />

        <!-- Temple 4 Doors (Sun God: Stages 10..12) -->
        <Door id="9"  doorX="220" doorY="35"  frogX="248" frogY="86" />
        <Door id="10" doorX="291" doorY="35"  frogX="324" frogY="86" />
        <Door id="11" doorX="369" doorY="35"  frogX="408" frogY="85" />

        <!-- Secret Temple 5 Door (The Void: Stage 13) -->
        <Door id="12" doorX="291" doorY="176" frogX="323" frogY="201" />
    </AdventureDoors>

    <!-- ===================================================================== -->
    <!-- 3. Adventure Navigation Buttons                                       -->
    <!-- ===================================================================== -->
    <AdventureButtons>
        <MainMenu x="0" y="438" />
        <Play x="542" y="441" />
    </AdventureButtons>

    <!-- ===================================================================== -->
    <!-- 4. Adventure Screen UI Labels & Stats                                 -->
    <!-- ===================================================================== -->
    <AdventureLabels>
        <AdventureTitle x="0" y="0" />
        <HighscoreTitle x="456" y="0" />
        <BottomBox x="289" y="382" />
        <StageNum x="344" y="396" />
        <StageText y="422" centerX="326" />
        <Subtitle y="456" centerX="326" />
        <HighscoreScores x="575" y="70" />
        <HighscoreDate x="567" />
        <HighscoreNames x="470" y="70" />
        <HighscoreRow spacing="18" />
        <InfoBox x="20" y="60" w="150" h="100" lineSpacing="14" />
        <!-- Secret Stage 13 Banner Typography (Unified with BottomBox, StageNum, StageText, Subtitle) -->
        <Stage13Badge x="289" y="382" />
        <Stage13Num x="344" y="396" />
        <Stage13Title y="422" centerX="326" />
        <Stage13Subtitle y="456" centerX="326" />
    </AdventureLabels>

    <!-- ===================================================================== -->
    <!-- 5. Gauntlet Map Doors (id: 0..3)                                      -->
    <!-- ===================================================================== -->
    <GauntletDoors>
        <Door id="0" x="209" y="179" />
        <Door id="1" x="232" y="129" />
        <Door id="2" x="249" y="82" />
        <Door id="3" x="265" y="28" />
    </GauntletDoors>

    <!-- ===================================================================== -->
    <!-- 6. Gauntlet Navigation Buttons                                        -->
    <!-- ===================================================================== -->
    <GauntletButtons>
        <Practice x="177" y="444" />
        <Survival x="277" y="444" />
        <Back x="390" y="444" />
        <MainMenu x="10" y="422" />
        <Next x="506" y="413" />
        <Play x="505" y="446" />
    </GauntletButtons>

    <!-- ===================================================================== -->
    <!-- 7. Gauntlet Screen UI Labels & Controls                               -->
    <!-- ===================================================================== -->
    <GauntletLabels>
        <GauntletTitle x="0" y="0" />
        <DoorFrame x="170" y="220" />
        <HighscoreTitle x="434" y="0" />
        <DoorName x="170" y="427" />
        <PracticeText x="150" y="260" w="320" />
        <!-- Custom Map Indicator Badge Tag: 190 inside doorway -->
        <CustomMapTag x="190" y="260" />
        <Gem x="560" y="220" />
        <HighscoreScores x="575" y="70" />
        <HighscoreNames x="445" y="70" />
        <HighscoreRow spacing="18" />
        <HighscoreClip w="567" />
        <InfoBox x="20" y="60" w="150" h="100" lineSpacing="14" />
    </GauntletLabels>

    <!-- ===================================================================== -->
    <!-- 8. Main Menu Buttons & Frog Elements                                  -->
    <!-- ===================================================================== -->
    <MainMenu>
        <AdventureBtn x="452" y="64" />
        <GauntletBtn x="436" y="153" />
        <OptionsBtn x="418" y="236" />
        <MoreGamesBtn x="394" y="305" />
        <QuitBtn x="496" y="315" />
        <WelcomeText y="6" />
        <UserSwitchText y="38" />
        <FrogEyes x="191" y="331" />
        <EyeBlink x="188" y="247" />
        <Hat x="215" y="170" />
        <!-- Solar Flare Sun Ray Effects -->
        <Sun1 x="-63" y="-69" />
        <Sun2 x="-63" y="-69" />
        <!-- Eye Raycast Starting Coordinates -->
        <EyeRay1 x="29" y="25" />
        <EyeRay2 x="87" y="16" />
        <!-- Eye Idle Pupil Resting Coordinates -->
        <EyeIdle1 x="219" y="368" />
        <EyeIdle2 x="276" y="355" />
    </MainMenu>

    <!-- ===================================================================== -->
    <!-- 9. More Games Screen Quadrants                                        -->
    <!-- ===================================================================== -->
    <MoreGames>
        <Thumb0 x="58" y="107" w="250" h="150" />
        <Thumb1 x="330" y="107" w="250" h="150" />
        <Thumb2 x="58" y="277" w="250" h="150" />
        <Thumb3 x="330" y="277" w="250" h="150" />
        <BackBtn x="164" y="445" />
    </MoreGames>

    <!-- ===================================================================== -->
    <!-- 10. Loading Screen Elements                                           -->
    <!-- ===================================================================== -->
    <LoadingScreen>
        <!-- Horizontal & Vertical position of stone loader progress bar -->
        <LoadingBar x="128" y="349" />
        <!-- Vertical baseline of "CLICK HERE TO PLAY!" button -->
        <ClickToPlay y="430" />
    </LoadingScreen>

    <!-- ===================================================================== -->
    <!-- 11. In-Game HUD & Banners                                             -->
    <!-- ===================================================================== -->
    <InGameHUD>
        <!-- Offset in pixels from bottom-right screen edge for level banner (e.g. "RABBIT 1") -->
        <LevelBanner offsetX="40" offsetY="40" />
        <!-- Center coordinates in 640x480 space for lives banner ("%d LIVES LEFT", "LAST LIFE!") -->
        <LivesBanner centerX="320" centerY="240" />
        <!-- In-Game Stone Menubar HUD Positions (livesX, stageCX, scoreRX, zumaX, menuX) -->
        <Menubar livesX="28" stageCX="200" scoreRX="360" zumaX="409" menuX="540" />
        <!-- Granular Menubar widgets -->
        <LivesPos x="28" y="6" spacing="26" />
        <StageName centerX="200" y="8" font="Cancun12" color="#FFF000" />
        <ScoreText rightX="360" y="8" font="Cancun12" color="#FFF000" />
        <ProgressBar x="409" y="2" w="178" h="24" />
        <MenuBtn x="540" y="4" w="67" h="27" />
        <!-- Menubar Safety Margins (top, bottom, left, right) -->
        <MenubarMargins top="50" bottom="100" left="200" right="150" />
    </InGameHUD>

    <!-- ===================================================================== -->
    <!-- 12. Stage Complete Cutscene Coordinates                               -->
    <!-- ===================================================================== -->
    <StageComplete>
        <!-- Baseline Y coordinate for "STAGE %d" text -->
        <StageText y="150" />
        <!-- Baseline Y coordinate for "COMPLETE" banner and magical sparkles -->
        <CompleteText y="250" />
        <!-- Destination Y coordinate for final frog zoom-out in stage 13-1 -->
        <FrogTarget y="200" />
        <!-- Golden Frog Hop Trajectory Waypoints (bx: hop 1, cx: hop 2, dx: landing center) -->
        <FrogWaypoints bx="150" cx="500" dx="320" />
    </StageComplete>

    <!-- ===================================================================== -->
    <!-- 13. Temple Cleared / Congratulations Dialog Box                       -->
    <!-- ===================================================================== -->
    <TempleCleared>
        <ContinueBtn x="410" y="450" />
        <Title y="120" />
    </TempleCleared>

    <!-- ===================================================================== -->
    <!-- 14. End Credits Screen Layout                                         -->
    <!-- ===================================================================== -->
    <CreditsScreen>
        <!-- Distance in pixels from right screen edge for Whatever button -->
        <WhateverBtn offsetX="130" />
        <!-- Center X coordinate for scrolling credit text lines -->
        <CreditsText centerX="320" />
        <!-- Starting Y coordinate where credits roll up onto the display -->
        <ScrollStart y="480" />
    </CreditsScreen>

    <!-- ===================================================================== -->
    <!-- 15. Help & Instructions Screen Elements                               -->
    <!-- ===================================================================== -->
    <HelpScreen>
        <!-- Background stone tablet frame (IMAGE_HELP_BACK) -->
        <HelpBack x="11" y="51" />
        <!-- Skull compartment graphic and descriptive label -->
        <Skull x="65" y="20" />
        <!-- Coin bonus graphic and score text -->
        <Coin x="282" y="45" />
        <!-- Frog marble swapping mechanic icon -->
        <Frog x="500" y="65" />
        <!-- Header instruction lines (uncovered from stone frame) -->
        <TopText1 x="30" y="40" />
        <TopText2 x="8" y="40" />
        <!-- Marble swap tutorial button and mouse pointer -->
        <SwapClick x="560" y="55" />
        <SwapMouse x="580" y="60" />
        <!-- Tutorial target marble hit coordinates -->
        <BallTarget x="240" y="160" />
        <!-- Dialog Controls -->
        <DontShowCheckbox x="14" y="437" />
        <DoneBtn x="450" y="437" w="180" h="48" />
        <!-- DevTester Instructions Tab (Temple 5 preview & middle mouse cheat) -->
        <DevTemple5 x="225" y="114" />
        <DevMouseM x="465" y="145" />
    </HelpScreen>

    <!-- ===================================================================== -->
    <!-- 16. Universal Modal & In-Game Dialog Windows                          -->
    <!-- ===================================================================== -->
    <Dialogs>
        <!-- Minimum distance from top screen edge when centering dialogs -->
        <Dialog minTop="10" />
    </Dialogs>

    <!-- ===================================================================== -->
    <!-- 17. DevTester Help Screen & Testing Kit Cheats Layout                 -->
    <!-- ===================================================================== -->
    <DevHelpScreen>
        <!-- Header title "DEVELOPER MODE" and subtitle -->
        <HeaderTitle x="320" y="28" />
        <HeaderSubtitle x="320" y="78" />

        <!-- Dual Column Base Centers (Left: Adventure/Cheats, Right: Gauntlet/Demo) -->
        <Columns col1X="162" col2X="478" />

        <!-- Section 1 (Left): Adventure Mode -->
        <AdvHeader y="108" />
        <Temple5Preview x="67" y="114" />
        <AdvBullets x="30" y="206" spacing="18" />

        <!-- Section 2 (Right): Gauntlet Mode -->
        <GauntHeader y="108" />
        <GauntBullets x="343" y="132" spacing="21" />

        <!-- Section 3 (Bottom Left): Middle Mouse Button Cheat -->
        <CheatHeader y="282" />
        <CheatBullets x="30" y="304" spacing="18" />

        <!-- Section 4 (Bottom Right): Interactive 5-Ball Demo & Animation -->
        <DemoBalls x="478" y="295" spacing="32" />
        <DemoMouse x="508" y="350" />
        <DemoClick x="458" y="362" />
        <DemoClear x="478" y="303" />

        <!-- DevTester Access Dialog Window (ID 999) -->
        <DevDialog width="380" minTop="10" />
    </DevHelpScreen>

    <!-- ===================================================================== -->
    <!-- 18. In-Game Frog Shooter Components & Offsets (1:1 Unscaled Pixels)  -->
    <!-- ===================================================================== -->
    <FrogShooter>
        <Eyes offsetX="-29" offsetY="-12" rotCenterX="29" rotCenterY="12" />
        <Tongue offsetX="-16" offsetY="-3" rotCenterX="16" rotCenterY="3" restLen="37" />
        <NextBall offsetX="-7" offsetY="-32" rotCenterX="7" rotCenterY="32" />
        <MouthBall offsetX="1" offsetY="25" />
        <BodyBottom offsetX="-54" offsetY="-54" rotCenterX="54" rotCenterY="54" />
        <BodyTop offsetX="-23" offsetY="-42" rotCenterX="23" rotCenterY="42" />
    </FrogShooter>
</Layout>
"""


def detect_game_resolution(zuma_dir):
    """
    Detects target resolution from Zuma.exe .zres section or imagescustomres assets.
    Defaults to 1200x675 if custom resolution assets are present, else 640x480.
    """
    exe_path = os.path.join(zuma_dir, 'Zuma.exe')
    if os.path.exists(exe_path):
        try:
            with open(exe_path, 'rb') as f:
                data = f.read()
            # Search for .zres section header
            idx = data.find(b'.zres\0\0\0')
            if idx != -1 and idx + 40 <= len(data):
                sec_raw_ptr = int.from_bytes(data[idx+20:idx+24], 'little')
                if sec_raw_ptr > 0 and sec_raw_ptr + 0x50 <= len(data):
                    magic = int.from_bytes(data[sec_raw_ptr:sec_raw_ptr+4], 'little')
                    if magic == 0x53455A52: # 'RZES'
                        w = int.from_bytes(data[sec_raw_ptr+0x48:sec_raw_ptr+0x4C], 'little')
                        h = int.from_bytes(data[sec_raw_ptr+0x4C:sec_raw_ptr+0x50], 'little')
                        if w >= 320 and h >= 240:
                            return w, h
        except Exception:
            pass

    # Fallback to imagescustomres inspection
    custom_dir = os.path.join(zuma_dir, 'imagescustomres')
    if os.path.isdir(custom_dir):
        for cand in ['mmscreen.jpg', 'gauntscreen.jpg', 'loadingscreen.jpg']:
            cp = os.path.join(custom_dir, cand)
            if os.path.exists(cp):
                try:
                    from PIL import Image
                    with Image.open(cp) as im:
                        if im.size[0] >= 320 and im.size[1] >= 240:
                            return im.size[0], im.size[1]
                except Exception:
                    pass
        return 1200, 675

    return 640, 480


def extract_engine_coordinates(exe_path):
    """
    Scans Zuma.exe binary for dynamic coordinate opcodes with canonical 640x480 fallbacks.
    """
    coords = {
        'adv_temple1_x': 0, 'adv_temple1_y': 188,
        'adv_temple2_x': 0, 'adv_temple2_y': 112,
        'adv_temple3_x': 395, 'adv_temple3_y': 125,
        'adv_temple4_x': 174, 'adv_temple4_y': 1,
        'adv_temple5_x': 126, 'adv_temple5_y': 148,
        'adv_middle_x': 0, 'adv_middle_y': 72,
        'adv_btn_mm_x': 0, 'adv_btn_mm_y': 438,
        'adv_btn_play_x': 542, 'adv_btn_play_y': 441,
        'gaunt_btn_back_x': 177, 'gaunt_btn_back_y': 444,
        'gaunt_btn_play_x': 277, 'gaunt_btn_play_y': 444,
        'gaunt_btn_next_x': 390, 'gaunt_btn_next_y': 444,
        'gaunt_btn_mm_x': 10, 'gaunt_btn_mm_y': 422,
        'gaunt_btn_surv_x': 506, 'gaunt_btn_surv_y': 413,
        'gaunt_btn_prac_x': 505, 'gaunt_btn_prac_y': 446,
        'mg_back_x': 164, 'mg_back_y': 445,
        'mm_btn1_x': 452, 'mm_btn1_y': 64,
        'mm_btn2_x': 436, 'mm_btn2_y': 153,
        'mm_btn3_x': 418, 'mm_btn3_y': 236,
        'mm_btn4_x': 394, 'mm_btn4_y': 305,
        'mm_btn5_x': 496, 'mm_btn5_y': 315,
        'mm_hat_x': 188,  'mm_hat_y': 247,
        'mm_eyes_x': 191, 'mm_eyes_y': 331,
        'frog_eyes_offset_x': -29, 'frog_eyes_offset_y': -12, 'frog_eyes_rot_x': 29, 'frog_eyes_rot_y': 12,
        'frog_tongue_offset_x': -16, 'frog_tongue_offset_y': -3, 'frog_tongue_rot_x': 16, 'frog_tongue_rot_y': 3, 'frog_tongue_rest_len': 37,
        'frog_next_ball_offset_x': -7, 'frog_next_ball_offset_y': -32, 'frog_next_ball_rot_x': 7, 'frog_next_ball_rot_y': 32,
        'frog_mouth_ball_offset_x': 1, 'frog_mouth_ball_offset_y': 25,
        'frog_body_bottom_offset_x': -54, 'frog_body_bottom_offset_y': -54, 'frog_body_bottom_rot_x': 54, 'frog_body_bottom_rot_y': 54,
        'frog_body_top_offset_x': -23, 'frog_body_top_offset_y': -42, 'frog_body_top_rot_x': 23, 'frog_body_top_rot_y': 42
    }
    if not os.path.exists(exe_path):
        return coords

    try:
        with open(exe_path, 'rb') as f:
            data = f.read()

        def find_pat(pat_str):
            parts = pat_str.strip().split()
            regex_bytes = b''
            for p in parts:
                if p == '??': regex_bytes += b'.'
                else: regex_bytes += bytes([int(p, 16)])
            m = re.search(regex_bytes, data, re.S)
            return m.start() if m else None

        # Temple 1
        pT1 = find_pat('55 8B EC A1 ?? ?? ?? ?? 56 57 8B 7D 08 68 ?? ?? ?? ?? 6A ?? 8B F1 50 8B CF E8')
        if pT1:
            coords['adv_temple1_y'] = int.from_bytes(data[pT1+14:pT1+18], 'little', signed=True)
            coords['adv_temple1_x'] = int.from_bytes(data[pT1+19:pT1+20], 'little', signed=True)

        # Temple 2 & 2V
        pT2 = find_pat('83 7B 64 03 6A ?? 6A ?? 7D')
        if pT2:
            coords['adv_temple2_y'] = int.from_bytes(data[pT2+5:pT2+6], 'little', signed=True)
            coords['adv_temple2_x'] = int.from_bytes(data[pT2+7:pT2+8], 'little', signed=True)

        # Temple 3 & 3V
        pT3 = find_pat('83 7B 64 06 6A ?? 68 ?? ?? ?? ?? 7D')
        if pT3:
            coords['adv_temple3_y'] = int.from_bytes(data[pT3+5:pT3+6], 'little', signed=True)
            coords['adv_temple3_x'] = int.from_bytes(data[pT3+7:pT3+11], 'little', signed=True)

        # Temple 4
        pT4 = find_pat('83 7E 64 09 0F 8C ?? ?? ?? ?? A1 ?? ?? ?? ?? 8B 7D 08 6A ?? 68 ?? ?? ?? ?? 50 8B CF E8')
        if pT4:
            coords['adv_temple4_y'] = int.from_bytes(data[pT4+19:pT4+20], 'little', signed=True)
            coords['adv_temple4_x'] = int.from_bytes(data[pT4+21:pT4+25], 'little', signed=True)

        # Middle
        pMid = find_pat('6A 48 6A 00 51 8B CF E8')
        if pMid:
            coords['adv_middle_y'] = int.from_bytes(data[pMid+1:pMid+2], 'little', signed=True)
            coords['adv_middle_x'] = int.from_bytes(data[pMid+3:pMid+4], 'little', signed=True)

        # Adventure Buttons
        pAdvBtns = find_pat('8D 87 B6 01 00 00 50 53 FF 52 34')
        if pAdvBtns:
            coords['adv_btn_mm_y'] = int.from_bytes(data[pAdvBtns+2:pAdvBtns+6], 'little', signed=True)
            coords['adv_btn_play_y'] = int.from_bytes(data[pAdvBtns+26:pAdvBtns+30], 'little', signed=True)
            coords['adv_btn_play_x'] = int.from_bytes(data[pAdvBtns+33:pAdvBtns+37], 'little', signed=True)

        # Gauntlet Buttons
        pGauntBtns = find_pat('8B 4E 60 8B 41 14 8B 11 50 8B 41 10 50 8D 83')
        if pGauntBtns:
            coords['gaunt_btn_back_y'] = int.from_bytes(data[pGauntBtns+15:pGauntBtns+19], 'little', signed=True)
            coords['gaunt_btn_back_x'] = int.from_bytes(data[pGauntBtns+22:pGauntBtns+26], 'little', signed=True)
            coords['gaunt_btn_play_y'] = int.from_bytes(data[pGauntBtns+45:pGauntBtns+49], 'little', signed=True)
            coords['gaunt_btn_play_x'] = int.from_bytes(data[pGauntBtns+52:pGauntBtns+56], 'little', signed=True)
            coords['gaunt_btn_next_y'] = int.from_bytes(data[pGauntBtns+75:pGauntBtns+79], 'little', signed=True)
            coords['gaunt_btn_next_x'] = int.from_bytes(data[pGauntBtns+82:pGauntBtns+86], 'little', signed=True)

        # More Games Back Button
        pMgBack = find_pat('81 C7 BD 01 00 00 57 81 C3 A4 00 00 00 53')
        if pMgBack:
            coords['mg_back_y'] = int.from_bytes(data[pMgBack+2:pMgBack+6], 'little', signed=True)
            coords['mg_back_x'] = int.from_bytes(data[pMgBack+9:pMgBack+13], 'little', signed=True)

        # Main Menu Buttons & Elements
        pBtn1 = find_pat('6A 40 68 C4 01 00 00')
        if pBtn1:
            coords['mm_btn1_y'] = data[pBtn1+1]
            coords['mm_btn1_x'] = int.from_bytes(data[pBtn1+3:pBtn1+7], 'little', signed=True)

        pBtn2 = find_pat('68 99 00 00 00 68 B4 01 00 00')
        if pBtn2:
            coords['mm_btn2_y'] = int.from_bytes(data[pBtn2+1:pBtn2+5], 'little', signed=True)
            coords['mm_btn2_x'] = int.from_bytes(data[pBtn2+6:pBtn2+10], 'little', signed=True)

        pBtn3 = find_pat('68 EC 00 00 00 68 A2 01 00 00')
        if pBtn3:
            coords['mm_btn3_y'] = int.from_bytes(data[pBtn3+1:pBtn3+5], 'little', signed=True)
            coords['mm_btn3_x'] = int.from_bytes(data[pBtn3+6:pBtn3+10], 'little', signed=True)

        pBtn4 = find_pat('68 31 01 00 00 68 8A 01 00 00')
        if pBtn4:
            coords['mm_btn4_y'] = int.from_bytes(data[pBtn4+1:pBtn4+5], 'little', signed=True)
            coords['mm_btn4_x'] = int.from_bytes(data[pBtn4+6:pBtn4+10], 'little', signed=True)

        pBtn5 = find_pat('68 3B 01 00 00 68 F0 01 00 00')
        if pBtn5:
            coords['mm_btn5_y'] = int.from_bytes(data[pBtn5+1:pBtn5+5], 'little', signed=True)
            coords['mm_btn5_x'] = int.from_bytes(data[pBtn5+6:pBtn5+10], 'little', signed=True)

        pHat = find_pat('F7 00 00 00 68 BC 00 00 00 51 8B CE')
        if pHat:
            coords['mm_hat_y'] = int.from_bytes(data[pHat:pHat+4], 'little', signed=True)
            coords['mm_hat_x'] = int.from_bytes(data[pHat+5:pHat+9], 'little', signed=True)

        pEyes = find_pat('BF 00 00 00 B9 4B')
        if pEyes:
            coords['mm_eyes_x'] = int.from_bytes(data[pEyes:pEyes+4], 'little', signed=True)
            coords['mm_eyes_y'] = int.from_bytes(data[pEyes+5:pEyes+9], 'little', signed=True)

        # FrogShooter offsets inside Gun::Draw & Gun::UpdateBallPos (1:1 sprite pixels)
        pGunDraw = find_pat('55 8B EC 83 EC 18 53 56 57 6A 00 8B F1')
        if pGunDraw and pGunDraw + 0x200 <= len(data):
            if data[pGunDraw+0x1C] == 0x6A and data[pGunDraw+0x1E] == 0x6A and data[pGunDraw+0x29:pGunDraw+0x2B] == b'\x83\xEB' and data[pGunDraw+0x30:pGunDraw+0x32] == b'\x83\xEF':
                bot_ry = int.from_bytes(data[pGunDraw+0x1D:pGunDraw+0x1E], 'little', signed=True)
                bot_rx = int.from_bytes(data[pGunDraw+0x1F:pGunDraw+0x20], 'little', signed=True)
                bot_oy = -int.from_bytes(data[pGunDraw+0x2B:pGunDraw+0x2C], 'little', signed=True)
                bot_ox = -int.from_bytes(data[pGunDraw+0x32:pGunDraw+0x33], 'little', signed=True)
                coords['frog_body_bottom_rot_y'] = bot_ry
                coords['frog_body_bottom_rot_x'] = bot_rx
                coords['frog_body_bottom_offset_y'] = bot_oy
                coords['frog_body_bottom_offset_x'] = bot_ox

                if data[pGunDraw+0x8D] == 0xB8 and data[pGunDraw+0x9E] == 0xB8 and data[pGunDraw+0xAE] == 0xBA and data[pGunDraw+0xB6] == 0x6A and data[pGunDraw+0xC1:pGunDraw+0xC3] == b'\x8D\x47':
                    tongue_eax = int.from_bytes(data[pGunDraw+0x8E:pGunDraw+0x92], 'little', signed=True)
                    tongue_rest = int.from_bytes(data[pGunDraw+0x9F:pGunDraw+0xA3], 'little', signed=True)
                    tongue_edx = int.from_bytes(data[pGunDraw+0xAF:pGunDraw+0xB3], 'little', signed=True)
                    coords['frog_tongue_offset_y'] = bot_oy + tongue_eax
                    coords['frog_tongue_rest_len'] = tongue_rest
                    coords['frog_tongue_rot_y'] = tongue_edx - tongue_eax
                    coords['frog_tongue_rot_x'] = int.from_bytes(data[pGunDraw+0xB7:pGunDraw+0xB8], 'little', signed=True)
                    coords['frog_tongue_offset_x'] = bot_ox + int.from_bytes(data[pGunDraw+0xC3:pGunDraw+0xC4], 'little', signed=True)

                if data[pGunDraw+0x128] == 0x6A and data[pGunDraw+0x12A] == 0x6A and data[pGunDraw+0x132:pGunDraw+0x134] == b'\x8D\x43' and data[pGunDraw+0x13C:pGunDraw+0x13E] == b'\x8D\x57':
                    coords['frog_next_ball_rot_y'] = int.from_bytes(data[pGunDraw+0x129:pGunDraw+0x12A], 'little', signed=True)
                    coords['frog_next_ball_rot_x'] = int.from_bytes(data[pGunDraw+0x12B:pGunDraw+0x12C], 'little', signed=True)
                    coords['frog_next_ball_offset_y'] = bot_oy + int.from_bytes(data[pGunDraw+0x134:pGunDraw+0x135], 'little', signed=True)
                    coords['frog_next_ball_offset_x'] = bot_ox + int.from_bytes(data[pGunDraw+0x13E:pGunDraw+0x13F], 'little', signed=True)

                if data[pGunDraw+0x16A] == 0x6A and data[pGunDraw+0x16C] == 0x6A and data[pGunDraw+0x174:pGunDraw+0x176] == b'\x8D\x43' and data[pGunDraw+0x178:pGunDraw+0x17A] == b'\x8D\x4F':
                    coords['frog_body_top_rot_y'] = int.from_bytes(data[pGunDraw+0x16B:pGunDraw+0x16C], 'little', signed=True)
                    coords['frog_body_top_rot_x'] = int.from_bytes(data[pGunDraw+0x16D:pGunDraw+0x16E], 'little', signed=True)
                    coords['frog_body_top_offset_y'] = bot_oy + int.from_bytes(data[pGunDraw+0x176:pGunDraw+0x177], 'little', signed=True)
                    coords['frog_body_top_offset_x'] = bot_ox + int.from_bytes(data[pGunDraw+0x17A:pGunDraw+0x17B], 'little', signed=True)

                if data[pGunDraw+0x1EA] == 0x6A and data[pGunDraw+0x1EC] == 0x6A and data[pGunDraw+0x1F1:pGunDraw+0x1F3] == b'\x83\xC3' and data[pGunDraw+0x1FB:pGunDraw+0x1FD] == b'\x83\xC7':
                    coords['frog_eyes_rot_y'] = int.from_bytes(data[pGunDraw+0x1EB:pGunDraw+0x1EC], 'little', signed=True)
                    coords['frog_eyes_rot_x'] = int.from_bytes(data[pGunDraw+0x1ED:pGunDraw+0x1EE], 'little', signed=True)
                    coords['frog_eyes_offset_y'] = bot_oy + int.from_bytes(data[pGunDraw+0x1F3:pGunDraw+0x1F4], 'little', signed=True)
                    coords['frog_eyes_offset_x'] = bot_ox + int.from_bytes(data[pGunDraw+0x1FD:pGunDraw+0x1FE], 'little', signed=True)

        pGunUpdate = find_pat('55 8B EC 83 EC 10 56 8B F1 8B 56 2C 85 D2')
        if pGunUpdate and pGunUpdate + 0x35 <= len(data):
            if data[pGunUpdate+0x20:pGunUpdate+0x22] == b'\x8D\x41':
                coords['frog_mouth_ball_offset_y'] = int.from_bytes(data[pGunUpdate+0x22:pGunUpdate+0x23], 'little', signed=True)
            op_x = data[pGunUpdate+0x31]
            if op_x == 0x40:
                coords['frog_mouth_ball_offset_x'] = 1
            elif op_x == 0x48:
                coords['frog_mouth_ball_offset_x'] = -1
            elif op_x == 0x90:
                coords['frog_mouth_ball_offset_x'] = 0
    except Exception:
        pass

    return coords


def ensure_layout_xml(zuma_dir, target_w=None, target_h=None):
    """
    Extracts Zuma.exe engine coordinates, scales them for target resolution,
    and writes populated properties/layout.xml into the target game directory.
    All comments are strictly kept in English.
    """
    prop_dir = os.path.join(zuma_dir, 'properties')
    os.makedirs(prop_dir, exist_ok=True)
    dst_layout = os.path.join(prop_dir, 'layout.xml')

    if target_w is None or target_h is None:
        target_w, target_h = detect_game_resolution(zuma_dir)

    target_w = max(320, int(target_w))
    target_h = max(240, int(target_h))
    scale = min(target_w / 640.0, target_h / 480.0)

    exe_path = os.path.join(zuma_dir, 'Zuma.exe')
    dyn = extract_engine_coordinates(exe_path)

    # 640x480 Canonical baseline
    base_coords = {
        'AdvBack': {'x': 0, 'y': 0},
        'Temple1': {'x': dyn['adv_temple1_x'], 'y': dyn['adv_temple1_y']},
        'Temple2': {'x': dyn['adv_temple2_x'], 'y': dyn['adv_temple2_y']},
        'Temple2V': {'x': dyn['adv_temple2_x'], 'y': dyn['adv_temple2_y']},
        'Temple3': {'x': dyn['adv_temple3_x'], 'y': dyn['adv_temple3_y']},
        'Temple3V': {'x': dyn['adv_temple3_x'], 'y': dyn['adv_temple3_y']},
        'Temple4': {'x': dyn['adv_temple4_x'], 'y': dyn['adv_temple4_y']},
        'Temple5': {'x': dyn['adv_temple5_x'], 'y': dyn['adv_temple5_y']},
        'Middle': {'x': dyn['adv_middle_x'], 'y': dyn['adv_middle_y']},

        'AdvDoors': [
            {'id': '0', 'doorX': 226, 'doorY': 300, 'frogX': 256, 'frogY': 361},
            {'id': '1', 'doorX': 296, 'doorY': 270, 'frogX': 327, 'frogY': 364},
            {'id': '2', 'doorX': 366, 'doorY': 300, 'frogX': 398, 'frogY': 360},
            {'id': '3', 'doorX': 0,   'doorY': 164, 'frogX': 56,  'frogY': 218},
            {'id': '4', 'doorX': 69,  'doorY': 159, 'frogX': 116, 'frogY': 201},
            {'id': '5', 'doorX': 120, 'doorY': 155, 'frogX': 167, 'frogY': 188},
            {'id': '6', 'doorX': 452, 'doorY': 154, 'frogX': 462, 'frogY': 188},
            {'id': '7', 'doorX': 509, 'doorY': 154, 'frogX': 521, 'frogY': 192},
            {'id': '8', 'doorX': 568, 'doorY': 154, 'frogX': 584, 'frogY': 196},
            {'id': '9', 'doorX': 220, 'doorY': 35,  'frogX': 248, 'frogY': 86},
            {'id': '10', 'doorX': 291, 'doorY': 35,  'frogX': 324, 'frogY': 86},
            {'id': '11', 'doorX': 369, 'doorY': 35,  'frogX': 408, 'frogY': 85},
            {'id': '12', 'doorX': 291, 'doorY': 176, 'frogX': 323, 'frogY': 201},
        ],

        'AdvButtons_MainMenu': {'x': dyn['adv_btn_mm_x'], 'y': dyn['adv_btn_mm_y']},
        'AdvButtons_Play': {'x': dyn['adv_btn_play_x'], 'y': dyn['adv_btn_play_y']},

        'AdventureTitle': {'x': 0, 'y': 0},
        'AdvHighscoreTitle': {'x': 456, 'y': 0},
        'BottomBox': {'x': 289, 'y': 382},
        'StageNum': {'x': 344, 'y': 396},
        'StageText': {'y': 422, 'centerX': 326},
        'Subtitle': {'y': 456, 'centerX': 326},
        'AdvHighscoreScores': {'x': 575, 'y': 70},
        'AdvHighscoreDate': {'x': 567},
        'AdvHighscoreNames': {'x': 470, 'y': 70},
        'AdvHighscoreRow': {'spacing': 18},
        'AdvInfoBox': {'x': 20, 'y': 60, 'w': 150, 'h': 100, 'lineSpacing': 14},
        'Stage13Badge': {'x': 289, 'y': 382},
        'Stage13Num': {'x': 344, 'y': 396},
        'Stage13Title': {'y': 422, 'centerX': 326},
        'Stage13Subtitle': {'y': 456, 'centerX': 326},

        'GauntDoors': [
            {'id': '0', 'x': 209, 'y': 179},
            {'id': '1', 'x': 232, 'y': 129},
            {'id': '2', 'x': 249, 'y': 82},
            {'id': '3', 'x': 265, 'y': 28},
        ],

        'Gaunt_Back': {'x': dyn['gaunt_btn_back_x'], 'y': dyn['gaunt_btn_back_y']},
        'Gaunt_Play': {'x': dyn['gaunt_btn_play_x'], 'y': dyn['gaunt_btn_play_y']},
        'Gaunt_Next': {'x': dyn['gaunt_btn_next_x'], 'y': dyn['gaunt_btn_next_y']},
        'Gaunt_MainMenu': {'x': dyn['gaunt_btn_mm_x'], 'y': dyn['gaunt_btn_mm_y']},
        'Gaunt_Survival': {'x': dyn['gaunt_btn_surv_x'], 'y': dyn['gaunt_btn_surv_y']},
        'Gaunt_Practice': {'x': dyn['gaunt_btn_prac_x'], 'y': dyn['gaunt_btn_prac_y']},

        'GauntletTitle': {'x': 0, 'y': 0},
        'DoorFrame': {'x': 170, 'y': 220, 'w': 320, 'h': 240},
        'GauntHighscoreTitle': {'x': 434, 'y': 0},
        'DoorName': {'x': 170, 'y': 427},
        'PracticeText': {'x': 150, 'y': 260},
        'CustomMapTag': {'x': 190, 'y': 260},
        'Gem': {'x': 560, 'y': 220},
        'GauntHighscoreScores': {'x': 575, 'y': 70},
        'GauntHighscoreNames': {'x': 445, 'y': 70},
        'GauntHighscoreRow': {'spacing': 18},
        'HighscoreClip': {'w': 567},
        'GauntInfoBox': {'x': 20, 'y': 60, 'w': 150, 'h': 100, 'lineSpacing': 14},

        'AdventureBtn': {'x': dyn['mm_btn1_x'], 'y': dyn['mm_btn1_y']},
        'GauntletBtn': {'x': dyn['mm_btn2_x'], 'y': dyn['mm_btn2_y']},
        'OptionsBtn': {'x': dyn['mm_btn3_x'], 'y': dyn['mm_btn3_y']},
        'MoreGamesBtn': {'x': dyn['mm_btn4_x'], 'y': dyn['mm_btn4_y']},
        'QuitBtn': {'x': dyn['mm_btn5_x'], 'y': dyn['mm_btn5_y']},
        'WelcomeText': {'y': 2},
        'UserSwitchText': {'y': 43},
        'FrogEyes': {'x': dyn['mm_eyes_x'], 'y': dyn['mm_eyes_y']},
        'Hat': {'x': dyn['mm_hat_x'], 'y': dyn['mm_hat_y']},
        'Sun': {'x': -135, 'y': -140},
        'MMSun': {'x': 0, 'y': 0},
        'EyeRay1': {'x': 29, 'y': 25},
        'EyeRay2': {'x': 87, 'y': 16},
        'EyeIdle1': {'x': 219, 'y': 368},
        'EyeIdle2': {'x': 276, 'y': 355},

        'Thumb0': {'x': 58, 'y': 107, 'w': 250, 'h': 150},
        'Thumb1': {'x': 330, 'y': 107, 'w': 250, 'h': 150},
        'Thumb2': {'x': 58, 'y': 277, 'w': 250, 'h': 150},
        'Thumb3': {'x': 330, 'y': 277, 'w': 250, 'h': 150},
        'BackBtn': {'x': dyn['mg_back_x'], 'y': dyn['mg_back_y']},

        'LoadingBar': {'x': 128, 'y': 349},
        'ClickToPlay': {'y': 430},

        'LevelBanner': {'offsetX': 40, 'offsetY': 40},
        'LivesBanner': {'centerX': 320, 'centerY': 240},
        'Menubar': {'livesX': 28, 'stageCX': 200, 'scoreRX': 360, 'zumaX': 409, 'menuX': 540},
        'LivesPos': {'x': 28, 'y': 6, 'spacing': 26},
        'StageName': {'centerX': 200, 'y': 8, 'font': 'Cancun12', 'color': '#FFF000'},
        'ScoreText': {'rightX': 360, 'y': 8, 'font': 'Cancun12', 'color': '#FFF000'},
        'ProgressBar': {'x': 409, 'y': 2, 'w': 178, 'h': 24},
        'MenuBtn': {'x': 540, 'y': 4, 'w': 67, 'h': 27},
        'MenubarMargins': {'top': 50, 'bottom': 100, 'left': 200, 'right': 150},

        'StageComplete_StageText': {'x': 320, 'y': 150, 'align': 'top-center'},
        'CompleteText': {'x': 320, 'y': 250, 'align': 'top-center'},
        'FrogWriting': {'y': 250, 'align': 'top-center'},
        'FrogWaypoints': {'bx': 150, 'cx': 500, 'dx': 320, 'y': 250, 'align': 'center'},
        'FrogTarget': {'x': 320, 'y': 200, 'align': 'center'},

        'ContinueBtn': {'x': 410, 'y': 450, 'align': 'center'},
        'TempleCleared_Title': {'x': 320, 'y': 120, 'align': 'center'},
        'TikiHead': {'x': 50, 'y': 160, 'align': 'center'},
        'DialogText': {'x': 220, 'y': 180, 'width': 380, 'height': 150, 'align': 'center'},
        'FrogMedallion': {'x': 120, 'y': 380, 'align': 'center'},
        'FrogReply': {'x': 200, 'y': 280, 'align': 'center'},

        'WhateverBtn': {'offsetX': 130},
        'CreditsText': {'centerX': 320},
        'ScrollStart': {'y': 480},

        'HelpBack': {'x': 11, 'y': 51},
        'Skull': {'x': 65, 'y': 20},
        'Coin': {'x': 282, 'y': 45},
        'Frog': {'x': 500, 'y': 65},
        'TopText1': {'x': 30, 'y': 40},
        'TopText2': {'x': 8, 'y': 40},
        'SwapClick': {'x': 560, 'y': 55},
        'SwapMouse': {'x': 580, 'y': 60},
        'BallTarget': {'x': 240, 'y': 160},
        'DontShowCheckbox': {'x': 14, 'y': 437},
        'DoneBtn': {'x': 450, 'y': 437, 'w': 180, 'h': 48},
        'DevTemple5': {'x': 225, 'y': 114},
        'DevMouseM': {'x': 465, 'y': 145},

        'Dialog': {'minTop': 10, 'align': 'center'},
        'DevDialog': {'width': 380, 'minTop': 10, 'align': 'center'},

        'HeaderTitle': {'x': 320, 'y': 28},
        'HeaderSubtitle': {'x': 320, 'y': 78},
        'Columns': {'col1X': 162, 'col2X': 478},
        'AdvHeader': {'y': 108},
        'Temple5Preview': {'x': 67, 'y': 114},
        'AdvBullets': {'x': 30, 'y': 206, 'spacing': 18},
        'GauntHeader': {'y': 108},
        'GauntBullets': {'x': 343, 'y': 132, 'spacing': 21},
        'CheatHeader': {'y': 282},
        'CheatBullets': {'x': 30, 'y': 304, 'spacing': 18},
        'DemoBalls': {'x': 478, 'y': 295, 'spacing': 32},
        'DemoMouse': {'x': 508, 'y': 350},
        'DemoClick': {'x': 458, 'y': 362},
        'DemoClear': {'x': 478, 'y': 303},
        'FrogShooter': {
            'Eyes': {
                'offsetX': dyn['frog_eyes_offset_x'], 'offsetY': dyn['frog_eyes_offset_y'],
                'rotCenterX': dyn['frog_eyes_rot_x'], 'rotCenterY': dyn['frog_eyes_rot_y'],
            },
            'Tongue': {
                'offsetX': dyn['frog_tongue_offset_x'], 'offsetY': dyn['frog_tongue_offset_y'],
                'rotCenterX': dyn['frog_tongue_rot_x'], 'rotCenterY': dyn['frog_tongue_rot_y'],
                'restLen': dyn['frog_tongue_rest_len'],
            },
            'NextBall': {
                'offsetX': dyn['frog_next_ball_offset_x'], 'offsetY': dyn['frog_next_ball_offset_y'],
                'rotCenterX': dyn['frog_next_ball_rot_x'], 'rotCenterY': dyn['frog_next_ball_rot_y'],
            },
            'MouthBall': {
                'offsetX': dyn['frog_mouth_ball_offset_x'], 'offsetY': dyn['frog_mouth_ball_offset_y'],
            },
            'BodyBottom': {
                'offsetX': dyn['frog_body_bottom_offset_x'], 'offsetY': dyn['frog_body_bottom_offset_y'],
                'rotCenterX': dyn['frog_body_bottom_rot_x'], 'rotCenterY': dyn['frog_body_bottom_rot_y'],
            },
            'BodyTop': {
                'offsetX': dyn['frog_body_top_offset_x'], 'offsetY': dyn['frog_body_top_offset_y'],
                'rotCenterX': dyn['frog_body_top_rot_x'], 'rotCenterY': dyn['frog_body_top_rot_y'],
            },
        },
    }

    delta_x = (target_w - 640) // 2
    delta_y = (target_h - 480) // 2
    scale_w = target_w / 640.0
    stage_cx = target_w // 2
    stage_text_y = 150 + delta_y
    complete_cy = 250 + delta_y
    frog_bx = stage_cx - int(round(170.0 * scale_w))
    frog_cx = stage_cx + int(round(180.0 * scale_w))
    frog_dx = stage_cx
    frog_y = complete_cy
    frog_target_x = stage_cx
    frog_target_y = 200 + delta_y

    def sc(val):
        if isinstance(val, (int, float)):
            return str(int(round(val * scale)))
        return str(val)

    dlg_w = sc(base_coords["DialogText"]["width"])
    dlg_h = sc(base_coords["DialogText"]["height"])
    # Vanilla HelpScreen::Resize (FUN_00434520): bottom-anchored using unscaled 48px DialogButton height
    help_bottom_y = max(0, target_h - base_coords["DoneBtn"]["h"] + 5)

    lines = [
        '<?xml version="1.0" encoding="utf-8"?>',
        '<!--',
        '  =============================================================================  ',
        '  ZuCompleluxe UI Layout Configuration (properties/layout.xml)',
        f'  Generated automatically from Zuma.exe engine extraction scaled for {target_w}x{target_h}',
        f'  Resolution Scale Factor: {scale:.5f} (1:1 Direct Pixel Mapping)',
        '  All values are pure direct pixels without runtime multipliers.',
        '  =============================================================================  ',
        '-->',
        '<Layout>',
        '    <!-- ===================================================================== -->',
        '    <!-- 1. Adventure Map Temples Background Graphics                          -->',
        '    <!-- ===================================================================== -->',
        '    <AdventureTemples>',
        f'        <AdvBack x="{sc(base_coords["AdvBack"]["x"])}" y="{sc(base_coords["AdvBack"]["y"])}" />',
        f'        <Temple1 x="{sc(base_coords["Temple1"]["x"])}" y="{sc(base_coords["Temple1"]["y"])}" />',
        f'        <Temple2 x="{sc(base_coords["Temple2"]["x"])}" y="{sc(base_coords["Temple2"]["y"])}" />',
        f'        <Temple2V x="{sc(base_coords["Temple2V"]["x"])}" y="{sc(base_coords["Temple2V"]["y"])}" />',
        f'        <Temple3 x="{sc(base_coords["Temple3"]["x"])}" y="{sc(base_coords["Temple3"]["y"])}" />',
        f'        <Temple3V x="{sc(base_coords["Temple3V"]["x"])}" y="{sc(base_coords["Temple3V"]["y"])}" />',
        f'        <Temple4 x="{sc(base_coords["Temple4"]["x"])}" y="{sc(base_coords["Temple4"]["y"])}" />',
        '        <!-- Secret Temple 5: The Void (Stage 13) -->',
        f'        <Temple5 x="{sc(base_coords["Temple5"]["x"])}" y="{sc(base_coords["Temple5"]["y"])}" />',
        f'        <Middle x="{sc(base_coords["Middle"]["x"])}" y="{sc(base_coords["Middle"]["y"])}" />',
        '    </AdventureTemples>',
        '',
        '    <!-- ===================================================================== -->',
        '    <!-- 2. Adventure Map Doors (id: 0..12)                                    -->',
        '    <!-- ===================================================================== -->',
        '    <AdventureDoors>',
        '        <!-- Temple 1 Doors (Quetzalcoatl: Stages 1..3) -->'
    ]

    for d in base_coords['AdvDoors']:
        did = d['id']
        if did == '3':
            lines.append('        <!-- Temple 2 Doors (Popocatepetl: Stages 4..6) -->')
        elif did == '6':
            lines.append('        <!-- Temple 3 Doors (Centeotl: Stages 7..9) -->')
        elif did == '9':
            lines.append('        <!-- Temple 4 Doors (Sun God: Stages 10..12) -->')
        elif did == '12':
            lines.append('        <!-- Secret Temple 5 Door (The Void: Stage 13) -->')
        lines.append(f'        <Door id="{did}" doorX="{sc(d["doorX"])}" doorY="{sc(d["doorY"])}" frogX="{sc(d["frogX"])}" frogY="{sc(d["frogY"])}" />')

    lines += [
        '    </AdventureDoors>',
        '',
        '    <!-- ===================================================================== -->',
        '    <!-- 3. Adventure Navigation Buttons                                       -->',
        '    <!-- ===================================================================== -->',
        '    <AdventureButtons>',
        f'        <MainMenu x="{sc(base_coords["AdvButtons_MainMenu"]["x"])}" y="{sc(base_coords["AdvButtons_MainMenu"]["y"])}" />',
        f'        <Play x="{sc(base_coords["AdvButtons_Play"]["x"])}" y="{sc(base_coords["AdvButtons_Play"]["y"])}" />',
        '    </AdventureButtons>',
        '',
        '    <!-- ===================================================================== -->',
        '    <!-- 4. Adventure Screen UI Labels & Stats                                 -->',
        '    <!-- ===================================================================== -->',
        '    <AdventureLabels>',
        f'        <AdventureTitle x="{sc(base_coords["AdventureTitle"]["x"])}" y="{sc(base_coords["AdventureTitle"]["y"])}" />',
        f'        <HighscoreTitle x="{sc(base_coords["AdvHighscoreTitle"]["x"])}" y="{sc(base_coords["AdvHighscoreTitle"]["y"])}" />',
        f'        <BottomBox x="{sc(base_coords["BottomBox"]["x"])}" y="{sc(base_coords["BottomBox"]["y"])}" />',
        f'        <StageNum x="{sc(base_coords["StageNum"]["x"])}" y="{sc(base_coords["StageNum"]["y"])}" />',
        f'        <StageText y="{sc(base_coords["StageText"]["y"])}" centerX="{sc(base_coords["StageText"]["centerX"])}" />',
        f'        <Subtitle y="{sc(base_coords["Subtitle"]["y"])}" centerX="{sc(base_coords["Subtitle"]["centerX"])}" />',
        f'        <HighscoreScores x="{sc(base_coords["AdvHighscoreScores"]["x"])}" y="{sc(base_coords["AdvHighscoreScores"]["y"])}" />',
        f'        <HighscoreDate x="{sc(base_coords["AdvHighscoreDate"]["x"])}" />',
        f'        <HighscoreNames x="{sc(base_coords["AdvHighscoreNames"]["x"])}" y="{sc(base_coords["AdvHighscoreNames"]["y"])}" />',
        f'        <HighscoreRow spacing="{sc(base_coords["AdvHighscoreRow"]["spacing"])}" />',
        f'        <InfoBox x="{sc(base_coords["AdvInfoBox"]["x"])}" y="{sc(base_coords["AdvInfoBox"]["y"])}" w="{sc(base_coords["AdvInfoBox"]["w"])}" h="{sc(base_coords["AdvInfoBox"]["h"])}" lineSpacing="{sc(base_coords["AdvInfoBox"]["lineSpacing"])}" />',
        '        <!-- Secret Stage 13 Banner Typography (Unified with BottomBox, StageNum, StageText, Subtitle) -->',
        f'        <Stage13Badge x="{sc(base_coords["Stage13Badge"]["x"])}" y="{sc(base_coords["Stage13Badge"]["y"])}" />',
        f'        <Stage13Num x="{sc(base_coords["Stage13Num"]["x"])}" y="{sc(base_coords["Stage13Num"]["y"])}" />',
        f'        <Stage13Title y="{sc(base_coords["Stage13Title"]["y"])}" centerX="{sc(base_coords["Stage13Title"]["centerX"])}" />',
        f'        <Stage13Subtitle y="{sc(base_coords["Stage13Subtitle"]["y"])}" centerX="{sc(base_coords["Stage13Subtitle"]["centerX"])}" />',
        '    </AdventureLabels>',
        '',
        '    <!-- ===================================================================== -->',
        '    <!-- 5. Gauntlet Map Doors (id: 0..3)                                      -->',
        '    <!-- ===================================================================== -->',
        '    <GauntletDoors>'
    ]

    for d in base_coords['GauntDoors']:
        lines.append(f'        <Door id="{d["id"]}" x="{sc(d["x"])}" y="{sc(d["y"])}" />')

    lines += [
        '    </GauntletDoors>',
        '',
        '    <!-- ===================================================================== -->',
        '    <!-- 6. Gauntlet Navigation Buttons                                        -->',
        '    <!-- ===================================================================== -->',
        '    <GauntletButtons>',
        f'        <Back x="{sc(base_coords["Gaunt_Back"]["x"])}" y="{sc(base_coords["Gaunt_Back"]["y"])}" />',
        f'        <Play x="{sc(base_coords["Gaunt_Play"]["x"])}" y="{sc(base_coords["Gaunt_Play"]["y"])}" />',
        f'        <Next x="{sc(base_coords["Gaunt_Next"]["x"])}" y="{sc(base_coords["Gaunt_Next"]["y"])}" />',
        f'        <MainMenu x="{sc(base_coords["Gaunt_MainMenu"]["x"])}" y="{sc(base_coords["Gaunt_MainMenu"]["y"])}" />',
        f'        <Survival x="{sc(base_coords["Gaunt_Survival"]["x"])}" y="{sc(base_coords["Gaunt_Survival"]["y"])}" />',
        f'        <Practice x="{sc(base_coords["Gaunt_Practice"]["x"])}" y="{sc(base_coords["Gaunt_Practice"]["y"])}" />',
        '    </GauntletButtons>',
        '',
        '    <!-- ===================================================================== -->',
        '    <!-- 7. Gauntlet Screen UI Labels & Stats                                  -->',
        '    <!-- ===================================================================== -->',
        '    <GauntletLabels>',
        f'        <GauntletTitle x="{sc(base_coords["GauntletTitle"]["x"])}" y="{sc(base_coords["GauntletTitle"]["y"])}" />',
        f'        <DoorFrame x="{sc(base_coords["DoorFrame"]["x"])}" y="{sc(base_coords["DoorFrame"]["y"])}" w="{sc(base_coords["DoorFrame"]["w"])}" h="{sc(base_coords["DoorFrame"]["h"])}" />',
        f'        <HighscoreTitle x="{sc(base_coords["GauntHighscoreTitle"]["x"])}" y="{sc(base_coords["GauntHighscoreTitle"]["y"])}" />',
        f'        <DoorName x="{sc(base_coords["DoorName"]["x"])}" y="{sc(base_coords["DoorName"]["y"])}" />',
        f'        <PracticeText x="{sc(base_coords["PracticeText"]["x"])}" y="{sc(base_coords["PracticeText"]["y"])}" />',
        f'        <CustomMapTag x="{sc(base_coords["CustomMapTag"]["x"])}" y="{sc(base_coords["CustomMapTag"]["y"])}" />',
        f'        <Gem x="{sc(base_coords["Gem"]["x"])}" y="{sc(base_coords["Gem"]["y"])}" />',
        f'        <HighscoreScores x="{sc(base_coords["GauntHighscoreScores"]["x"])}" y="{sc(base_coords["GauntHighscoreScores"]["y"])}" />',
        f'        <HighscoreNames x="{sc(base_coords["GauntHighscoreNames"]["x"])}" y="{sc(base_coords["GauntHighscoreNames"]["y"])}" />',
        f'        <HighscoreRow spacing="{sc(base_coords["GauntHighscoreRow"]["spacing"])}" />',
        f'        <HighscoreClip w="{sc(base_coords["HighscoreClip"]["w"])}" />',
        f'        <InfoBox x="{sc(base_coords["GauntInfoBox"]["x"])}" y="{sc(base_coords["GauntInfoBox"]["y"])}" w="{sc(base_coords["GauntInfoBox"]["w"])}" h="{sc(base_coords["GauntInfoBox"]["h"])}" lineSpacing="{sc(base_coords["GauntInfoBox"]["lineSpacing"])}" />',
        '    </GauntletLabels>',
        '',
        '    <!-- ===================================================================== -->',
        '    <!-- 8. Main Menu Screen Components                                        -->',
        '    <!-- ===================================================================== -->',
        '    <MainMenu>',
        f'        <AdventureBtn x="{sc(base_coords["AdventureBtn"]["x"])}" y="{sc(base_coords["AdventureBtn"]["y"])}" />',
        f'        <GauntletBtn x="{sc(base_coords["GauntletBtn"]["x"])}" y="{sc(base_coords["GauntletBtn"]["y"])}" />',
        f'        <OptionsBtn x="{sc(base_coords["OptionsBtn"]["x"])}" y="{sc(base_coords["OptionsBtn"]["y"])}" />',
        f'        <MoreGamesBtn x="{sc(base_coords["MoreGamesBtn"]["x"])}" y="{sc(base_coords["MoreGamesBtn"]["y"])}" />',
        f'        <QuitBtn x="{sc(base_coords["QuitBtn"]["x"])}" y="{sc(base_coords["QuitBtn"]["y"])}" />',
        f'        <WelcomeText y="{sc(base_coords["WelcomeText"]["y"])}" />',
        f'        <UserSwitchText y="{sc(base_coords["UserSwitchText"]["y"])}" />',
        f'        <FrogEyes x="{sc(base_coords["FrogEyes"]["x"])}" y="{sc(base_coords["FrogEyes"]["y"])}" />',
        f'        <Hat x="{sc(base_coords["Hat"]["x"])}" y="{sc(base_coords["Hat"]["y"])}" />',
        f'        <Sun x="{sc(base_coords["Sun"]["x"])}" y="{sc(base_coords["Sun"]["y"])}" />',
        f'        <MMSun x="{sc(base_coords["MMSun"]["x"])}" y="{sc(base_coords["MMSun"]["y"])}" />',
        f'        <EyeRay1 x="{sc(base_coords["EyeRay1"]["x"])}" y="{sc(base_coords["EyeRay1"]["y"])}" />',
        f'        <EyeRay2 x="{sc(base_coords["EyeRay2"]["x"])}" y="{sc(base_coords["EyeRay2"]["y"])}" />',
        f'        <EyeIdle1 x="{sc(base_coords["EyeIdle1"]["x"])}" y="{sc(base_coords["EyeIdle1"]["y"])}" />',
        f'        <EyeIdle2 x="{sc(base_coords["EyeIdle2"]["x"])}" y="{sc(base_coords["EyeIdle2"]["y"])}" />',
        '    </MainMenu>',
        '',
        '    <!-- ===================================================================== -->',
        '    <!-- 9. More Games Screen Thumbnails & Navigation                          -->',
        '    <!-- ===================================================================== -->',
        '    <MoreGames>',
        f'        <Thumb0 x="{sc(base_coords["Thumb0"]["x"])}" y="{sc(base_coords["Thumb0"]["y"])}" w="{sc(base_coords["Thumb0"]["w"])}" h="{sc(base_coords["Thumb0"]["h"])}" />',
        f'        <Thumb1 x="{sc(base_coords["Thumb1"]["x"])}" y="{sc(base_coords["Thumb1"]["y"])}" w="{sc(base_coords["Thumb1"]["w"])}" h="{sc(base_coords["Thumb1"]["h"])}" />',
        f'        <Thumb2 x="{sc(base_coords["Thumb2"]["x"])}" y="{sc(base_coords["Thumb2"]["y"])}" w="{sc(base_coords["Thumb2"]["w"])}" h="{sc(base_coords["Thumb2"]["h"])}" />',
        f'        <Thumb3 x="{sc(base_coords["Thumb3"]["x"])}" y="{sc(base_coords["Thumb3"]["y"])}" w="{sc(base_coords["Thumb3"]["w"])}" h="{sc(base_coords["Thumb3"]["h"])}" />',
        f'        <BackBtn x="{sc(base_coords["BackBtn"]["x"])}" y="{sc(base_coords["BackBtn"]["y"])}" />',
        '    </MoreGames>',
        '',
        '    <!-- ===================================================================== -->',
        '    <!-- 10. Initial Loading Screen Components                                 -->',
        '    <!-- ===================================================================== -->',
        '    <LoadingScreen>',
        f'        <LoadingBar x="{sc(base_coords["LoadingBar"]["x"])}" y="{sc(base_coords["LoadingBar"]["y"])}" />',
        f'        <ClickToPlay y="{sc(base_coords["ClickToPlay"]["y"])}" />',
        '    </LoadingScreen>',
        '',
        '    <!-- ===================================================================== -->',
        '    <!-- 11. In-Game HUD & Menubar Typography                                  -->',
        '    <!-- ===================================================================== -->',
        '    <InGameHUD>',
        f'        <LevelBanner offsetX="{sc(base_coords["LevelBanner"]["offsetX"])}" offsetY="{sc(base_coords["LevelBanner"]["offsetY"])}" />',
        f'        <LivesBanner centerX="{sc(base_coords["LivesBanner"]["centerX"])}" centerY="{sc(base_coords["LivesBanner"]["centerY"])}" />',
        f'        <Menubar livesX="{sc(base_coords["Menubar"]["livesX"])}" stageCX="{sc(base_coords["Menubar"]["stageCX"])}" scoreRX="{sc(base_coords["Menubar"]["scoreRX"])}" zumaX="{sc(base_coords["Menubar"]["zumaX"])}" menuX="{sc(base_coords["Menubar"]["menuX"])}" />',
        f'        <LivesPos x="{sc(base_coords["LivesPos"]["x"])}" y="{sc(base_coords["LivesPos"]["y"])}" spacing="{sc(base_coords["LivesPos"]["spacing"])}" />',
        f'        <StageName centerX="{sc(base_coords["StageName"]["centerX"])}" y="{sc(base_coords["StageName"]["y"])}" font="{base_coords["StageName"]["font"]}" color="{base_coords["StageName"]["color"]}" />',
        f'        <ScoreText rightX="{sc(base_coords["ScoreText"]["rightX"])}" y="{sc(base_coords["ScoreText"]["y"])}" font="{base_coords["ScoreText"]["font"]}" color="{base_coords["ScoreText"]["color"]}" />',
        f'        <ProgressBar x="{sc(base_coords["ProgressBar"]["x"])}" y="{sc(base_coords["ProgressBar"]["y"])}" w="{sc(base_coords["ProgressBar"]["w"])}" h="{sc(base_coords["ProgressBar"]["h"])}" />',
        f'        <MenuBtn x="{sc(base_coords["MenuBtn"]["x"])}" y="{sc(base_coords["MenuBtn"]["y"])}" w="{sc(base_coords["MenuBtn"]["w"])}" h="{sc(base_coords["MenuBtn"]["h"])}" />',
        f'        <MenubarMargins top="{sc(base_coords["MenubarMargins"]["top"])}" bottom="{sc(base_coords["MenubarMargins"]["bottom"])}" left="{sc(base_coords["MenubarMargins"]["left"])}" right="{sc(base_coords["MenubarMargins"]["right"])}" />',
        '    </InGameHUD>',
        '',
        '    <!-- ===================================================================== -->',
        '    <!-- 12. Stage Complete Banner & Frog Animation                            -->',
        '    <!-- ===================================================================== -->',
        '    <StageComplete>',
        f'        <StageText x="{stage_cx}" y="{stage_text_y}" align="top-center" />',
        f'        <CompleteText x="{stage_cx}" y="{complete_cy}" align="center" />',
        f'        <FrogWriting y="{complete_cy}" align="top-center" />',
        f'        <FrogWaypoints bx="{frog_bx}" cx="{frog_cx}" dx="{frog_dx}" y="{frog_y}" align="center" />',
        f'        <FrogTarget x="{frog_target_x}" y="{frog_target_y}" align="center" />',
        '    </StageComplete>',
        '',
        '    <!-- ===================================================================== -->',
        '    <!-- 13. Temple Cleared / Congratulations Dialog Box                       -->',
        '    <!-- ===================================================================== -->',
        '    <TempleCleared>',
        f'        <ContinueBtn x="{410 + delta_x}" y="{450 + delta_y}" align="center" />',
        f'        <Title x="{stage_cx}" y="120" align="center" />',
        f'        <TikiHead x="{50 + delta_x}" y="{160 + delta_y}" align="center" />',
        f'        <DialogText x="{220 + delta_x}" y="{180 + delta_y}" width="{dlg_w}" height="{dlg_h}" align="center" />',
        f'        <FrogMedallion x="{120 + delta_x}" y="{290 + delta_y}" align="center" />',
        f'        <FrogReply x="{220 + delta_x}" y="{350 + delta_y}" align="center" />',
        '    </TempleCleared>',
        '',
        '    <!-- ===================================================================== -->',
        '    <!-- 14. End Credits Screen Layout                                         -->',
        '    <!-- ===================================================================== -->',
        '    <CreditsScreen>',
        '        <!-- Distance in pixels from right screen edge for Whatever button (130 px = 10 px margin) -->',
        '        <WhateverBtn offsetX="130" />',
        f'        <!-- Center X coordinate for scrolling credit text lines (dead center: {stage_cx}) -->',
        f'        <CreditsText centerX="{stage_cx}" />',
        f'        <!-- Starting Y coordinate where credits roll up onto the display -->',
        f'        <ScrollStart y="{target_h + 20}" />',
        '    </CreditsScreen>',
        '',
        '    <!-- ===================================================================== -->',
        '    <!-- 15. Help & Instructions Screen Elements                               -->',
        '    <!-- ===================================================================== -->',
        '    <HelpScreen>',
        f'        <HelpBack x="{sc(base_coords["HelpBack"]["x"])}" y="{sc(base_coords["HelpBack"]["y"])}" />',
        f'        <Skull x="{sc(base_coords["Skull"]["x"])}" y="{sc(base_coords["Skull"]["y"])}" />',
        f'        <Coin x="{sc(base_coords["Coin"]["x"])}" y="{sc(base_coords["Coin"]["y"])}" />',
        f'        <Frog x="{sc(base_coords["Frog"]["x"])}" y="{sc(base_coords["Frog"]["y"])}" />',
        f'        <TopText1 x="{sc(base_coords["TopText1"]["x"])}" y="{sc(base_coords["TopText1"]["y"])}" />',
        f'        <TopText2 x="{sc(base_coords["TopText2"]["x"])}" y="{sc(base_coords["TopText2"]["y"])}" />',
        f'        <SwapClick x="{sc(base_coords["SwapClick"]["x"])}" y="{sc(base_coords["SwapClick"]["y"])}" />',
        f'        <SwapMouse x="{sc(base_coords["SwapMouse"]["x"])}" y="{sc(base_coords["SwapMouse"]["y"])}" />',
        f'        <BallTarget x="{sc(base_coords["BallTarget"]["x"])}" y="{sc(base_coords["BallTarget"]["y"])}" />',
        f'        <DontShowCheckbox x="{sc(base_coords["DontShowCheckbox"]["x"])}" y="{help_bottom_y}" />',
        f'        <DoneBtn x="{sc(base_coords["DoneBtn"]["x"])}" y="{help_bottom_y}" w="{sc(base_coords["DoneBtn"]["w"])}" h="{base_coords["DoneBtn"]["h"]}" />',
        f'        <DevTemple5 x="{sc(base_coords["DevTemple5"]["x"])}" y="{sc(base_coords["DevTemple5"]["y"])}" />',
        f'        <DevMouseM x="{sc(base_coords["DevMouseM"]["x"])}" y="{sc(base_coords["DevMouseM"]["y"])}" />',
        '    </HelpScreen>',
        '',
        '    <!-- ===================================================================== -->',
        '    <!-- 16. Universal Modal & In-Game Dialog Windows                          -->',
        '    <!-- ===================================================================== -->',
        '    <Dialogs>',
        f'        <Dialog minTop="{sc(base_coords["Dialog"]["minTop"])}" align="{base_coords["Dialog"]["align"]}" />',
        f'        <DevDialog width="{sc(base_coords["DevDialog"]["width"])}" minTop="{sc(base_coords["DevDialog"]["minTop"])}" align="{base_coords["DevDialog"]["align"]}" />',
        '    </Dialogs>',
        '',
        '    <!-- ===================================================================== -->',
        '    <!-- 17. DevTester Help Screen & Testing Kit Cheats Layout                 -->',
        '    <!-- ===================================================================== -->',
        '    <DevHelpScreen>',
        f'        <HeaderTitle x="{sc(base_coords["HeaderTitle"]["x"])}" y="{sc(base_coords["HeaderTitle"]["y"])}" />',
        f'        <HeaderSubtitle x="{sc(base_coords["HeaderSubtitle"]["x"])}" y="{sc(base_coords["HeaderSubtitle"]["y"])}" />',
        f'        <Columns col1X="{sc(base_coords["Columns"]["col1X"])}" col2X="{sc(base_coords["Columns"]["col2X"])}" />',
        f'        <AdvHeader y="{sc(base_coords["AdvHeader"]["y"])}" />',
        f'        <Temple5Preview x="{sc(base_coords["Temple5Preview"]["x"])}" y="{sc(base_coords["Temple5Preview"]["y"])}" />',
        f'        <AdvBullets x="{sc(base_coords["AdvBullets"]["x"])}" y="{sc(base_coords["AdvBullets"]["y"])}" spacing="{sc(base_coords["AdvBullets"]["spacing"])}" />',
        f'        <GauntHeader y="{sc(base_coords["GauntHeader"]["y"])}" />',
        f'        <GauntBullets x="{sc(base_coords["GauntBullets"]["x"])}" y="{sc(base_coords["GauntBullets"]["y"])}" spacing="{sc(base_coords["GauntBullets"]["spacing"])}" />',
        f'        <CheatHeader y="{sc(base_coords["CheatHeader"]["y"])}" />',
        f'        <CheatBullets x="{sc(base_coords["CheatBullets"]["x"])}" y="{sc(base_coords["CheatBullets"]["y"])}" spacing="{sc(base_coords["CheatBullets"]["spacing"])}" />',
        f'        <DemoBalls x="{sc(base_coords["DemoBalls"]["x"])}" y="{sc(base_coords["DemoBalls"]["y"])}" spacing="{base_coords["DemoBalls"]["spacing"]}" />',
        f'        <DemoMouse x="{sc(base_coords["DemoMouse"]["x"])}" y="{sc(base_coords["DemoMouse"]["y"])}" />',
        f'        <DemoClick x="{sc(base_coords["DemoClick"]["x"])}" y="{sc(base_coords["DemoClick"]["y"])}" />',
        f'        <DemoClear x="{sc(base_coords["DemoClear"]["x"])}" y="{sc(base_coords["DemoClear"]["y"])}" />',
        f'        <DevDialog width="{sc(base_coords["DevDialog"]["width"])}" minTop="{sc(base_coords["DevDialog"]["minTop"])}" />',
        '    </DevHelpScreen>',
        '',
        '    <!-- ===================================================================== -->',
        '    <!-- 18. In-Game Frog Shooter Components & Offsets (1:1 Unscaled Pixels)  -->',
        '    <!-- ===================================================================== -->',
        '    <FrogShooter>',
        f'        <Eyes offsetX="{base_coords["FrogShooter"]["Eyes"]["offsetX"]}" offsetY="{base_coords["FrogShooter"]["Eyes"]["offsetY"]}" rotCenterX="{base_coords["FrogShooter"]["Eyes"]["rotCenterX"]}" rotCenterY="{base_coords["FrogShooter"]["Eyes"]["rotCenterY"]}" />',
        f'        <Tongue offsetX="{base_coords["FrogShooter"]["Tongue"]["offsetX"]}" offsetY="{base_coords["FrogShooter"]["Tongue"]["offsetY"]}" rotCenterX="{base_coords["FrogShooter"]["Tongue"]["rotCenterX"]}" rotCenterY="{base_coords["FrogShooter"]["Tongue"]["rotCenterY"]}" restLen="{base_coords["FrogShooter"]["Tongue"]["restLen"]}" />',
        f'        <NextBall offsetX="{base_coords["FrogShooter"]["NextBall"]["offsetX"]}" offsetY="{base_coords["FrogShooter"]["NextBall"]["offsetY"]}" rotCenterX="{base_coords["FrogShooter"]["NextBall"]["rotCenterX"]}" rotCenterY="{base_coords["FrogShooter"]["NextBall"]["rotCenterY"]}" />',
        f'        <MouthBall offsetX="{base_coords["FrogShooter"]["MouthBall"]["offsetX"]}" offsetY="{base_coords["FrogShooter"]["MouthBall"]["offsetY"]}" />',
        f'        <BodyBottom offsetX="{base_coords["FrogShooter"]["BodyBottom"]["offsetX"]}" offsetY="{base_coords["FrogShooter"]["BodyBottom"]["offsetY"]}" rotCenterX="{base_coords["FrogShooter"]["BodyBottom"]["rotCenterX"]}" rotCenterY="{base_coords["FrogShooter"]["BodyBottom"]["rotCenterY"]}" />',
        f'        <BodyTop offsetX="{base_coords["FrogShooter"]["BodyTop"]["offsetX"]}" offsetY="{base_coords["FrogShooter"]["BodyTop"]["offsetY"]}" rotCenterX="{base_coords["FrogShooter"]["BodyTop"]["rotCenterX"]}" rotCenterY="{base_coords["FrogShooter"]["BodyTop"]["rotCenterY"]}" />',
        '    </FrogShooter>',
        '</Layout>'
    ]

    xml_content = '\n'.join(lines) + '\n'
    with open(dst_layout, 'w', encoding='utf-8', newline='\r\n') as f:
        f.write(xml_content)
    print(f"  [OK] Generated populated properties/layout.xml scaled for {target_w}x{target_h} (scale={scale:.5f}) from Zuma.exe engine.")


def ensure_overlay_xml(zuma_dir):
    prop_dir = os.path.join(zuma_dir, 'properties')
    os.makedirs(prop_dir, exist_ok=True)
    dst_overlay = os.path.join(prop_dir, 'overlay.xml')
    tpl_overlay = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                               'assets', 'patch-only', 'properties', 'overlay.xml')
    if os.path.isfile(tpl_overlay):
        with open(tpl_overlay, 'r', encoding='utf-8') as f:
            content = f.read()
    else:
        content = (
            '<?xml version="1.0" encoding="utf-8"?>\n'
            '<!-- ZuCompleluxe Companion Overlay Configuration (properties/overlay.xml) -->\n'
            '<OverlayRules>\n'
            '    <!-- All auto-discovered <image>_overlay / _overlay1.._overlay16 layers default to "Normal" (ID 0). -->\n'
            '</OverlayRules>\n'
        )
    with open(dst_overlay, 'w', encoding='utf-8', newline='\r\n') as f:
        f.write(content)
    print("  [OK] Generated properties/overlay.xml (33 Affinity blend modes).")


if __name__ == '__main__':
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    flags = [a.lower() for a in sys.argv[1:] if a.startswith('--')]
    if not args:
        print("Usage: patch_assets.py <zuma_directory> [--lite]")
        sys.exit(1)
        
    z_dir = os.path.abspath(args[0])
    if not os.path.isdir(z_dir):
        print(f"[ERROR] Directory does not exist: {z_dir}")
        sys.exit(1)
        
    is_lite = '--lite' in flags or os.path.basename(os.path.abspath('.')).lower().endswith('-lite')
    
    # Sphere set mode: official (default) vs legacy (algorithmic color transformation)
    sphere_mode = 'official'
    for f in flags:
        if f.startswith('--spheres='):
            sphere_mode = f.split('=', 1)[1].strip().lower()
        elif f == '--legacy-spheres':
            sphere_mode = 'legacy'

    tbls = load_tables()
    
    clean_modules_bak(z_dir)
    patch_images(z_dir, tbls, is_lite=is_lite, sphere_mode=sphere_mode)
    patch_resources_file(z_dir, is_lite=is_lite)
    ensure_layout_xml(z_dir)
    if not is_lite:
        ensure_overlay_xml(z_dir)
    patch_dialog_button(z_dir, tbls)
    patch_temple5_media(z_dir)
    patch_dev_media(z_dir)
    patch_outscreen_media(z_dir)
    clean_modules_bak(z_dir)
    print("[DONE] Assets and XML patched successfully.")
