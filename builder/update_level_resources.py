"""
update_level_resources.py - Adaptive assets/full-game/ manifest generator.

Delegates to builder/zc_fullgame_gen.c (.build/zc_fullgame_gen.exe) so both
Full and Lite builds generate identical adaptive .rc/.inc manifests without
mutating tracked C or RC files.
"""

import os
import subprocess
import sys


def find_gcc(root_dir):
    candidates = [
        os.path.join(root_dir, "tools", "w64devkit", "bin", "gcc.exe"),
        os.path.join(root_dir, "..", "ZuCompleluxe", "tools", "w64devkit", "bin", "gcc.exe"),
        "gcc.exe",
    ]
    for c in candidates:
        if c == "gcc.exe" or os.path.isfile(c):
            return c
    return None


def main():
    root_dir = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    build_dir = os.path.join(root_dir, ".build")
    os.makedirs(build_dir, exist_ok=True)
    gen_exe = os.path.join(build_dir, "zc_fullgame_gen.exe")

    gcc = find_gcc(root_dir)
    if not gcc:
        print("[ERROR] gcc.exe not found.")
        return 1

    env = os.environ.copy()
    if os.path.isabs(gcc):
        env["PATH"] = os.path.dirname(gcc) + os.pathsep + env.get("PATH", "")

    src_c = os.path.join(root_dir, "builder", "zc_fullgame_gen.c")
    webp_inc = os.path.join(root_dir, "builder", "libwebp", "include")
    webp_dec = os.path.join(root_dir, "builder", "libwebp", "lib", "libwebpdecoder.a")
    webp_demux = os.path.join(root_dir, "builder", "libwebp", "lib", "libwebpdemux.a")
    webp_player = os.path.join(root_dir, "src", "zumawebp_player.c")

    if not os.path.isfile(webp_dec):
        alt_root = os.path.abspath(os.path.join(root_dir, "..", "ZuCompleluxe"))
        alt_dec = os.path.join(alt_root, "builder", "libwebp", "lib", "libwebpdecoder.a")
        if os.path.isfile(alt_dec):
            webp_inc = os.path.join(alt_root, "builder", "libwebp", "include")
            webp_dec = alt_dec
            webp_demux = os.path.join(alt_root, "builder", "libwebp", "lib", "libwebpdemux.a")
            webp_player = os.path.join(alt_root, "src", "zumawebp_player.c")

    cmd = [gcc, "-O2", "-s", "-Wall", "-Wextra", "-Werror"]
    if os.path.isfile(webp_dec) and os.path.isfile(webp_player):
        cmd += ["-DZC_HAS_WEBP", f"-I{os.path.join(root_dir, 'src')}", f"-I{webp_inc}",
                src_c, webp_player, "-o", gen_exe, webp_demux, webp_dec, "-lz"]
    else:
        cmd += [src_c, "-o", gen_exe, "-lz"]

    subprocess.run(cmd, cwd=root_dir, env=env, check=True)
    for mode in ("full", "lite"):
        if mode == "full" and not os.path.isfile(os.path.join(root_dir, "res", "zucompleluxe.rc")):
            continue
        subprocess.run([gen_exe, mode], cwd=root_dir, env=env, check=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
