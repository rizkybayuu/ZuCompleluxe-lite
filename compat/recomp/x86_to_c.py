#!/usr/bin/env python3
"""Static x86-32 PE -> C11 ARM64 AOT Recompiler for ZuCompleluxe."""

import os
import re
import struct
import subprocess
import sys
from collections import defaultdict

REG32 = ["eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"]
REG16 = ["ax", "cx", "dx", "bx", "sp", "bp", "si", "di"]
REG8L = ["al", "cl", "dl", "bl"]
REG8H = ["ah", "ch", "dh", "bh"]
ALL_REGS = set(REG32 + REG16 + REG8L + REG8H)

CC_MAP = {
    "o": 0, "no": 1,
    "b": 2, "c": 2, "nae": 2,
    "ae": 3, "nb": 3, "nc": 3,
    "e": 4, "z": 4,
    "ne": 5, "nz": 5,
    "be": 6, "na": 6,
    "a": 7, "nbe": 7,
    "s": 8, "ns": 9,
    "p": 10, "pe": 10,
    "np": 11, "po": 11,
    "l": 12, "nge": 12,
    "ge": 13, "nl": 13,
    "le": 14, "ng": 14,
    "g": 15, "nle": 15,
}

MEM_SIZE_BITS = {
    "byte": 8,
    "word": 16,
    "dword": 32,
    "qword": 64,
    "tbyte": 80,
    "xword": 80,
    "xmmword": 128,
}


def read_pe_info(path):
    with open(path, "rb") as f:
        data = f.read()
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    coff_off = pe_off + 4
    nsec, = struct.unpack_from("<H", data, coff_off + 2)
    opt_sz, = struct.unpack_from("<H", data, coff_off + 16)
    opt_off = coff_off + 20
    oep_rva, = struct.unpack_from("<I", data, opt_off + 16)
    image_base, = struct.unpack_from("<I", data, opt_off + 28)
    exp_rva, exp_sz = struct.unpack_from("<II", data, opt_off + 96)

    sec_off = opt_off + opt_sz
    secs = []
    for i in range(nsec):
        o = sec_off + i * 40
        name = data[o:o + 8].split(b"\x00", 1)[0].decode("latin1")
        vsz, rva, rsz, raw_off = struct.unpack_from("<IIII", data, o + 8)
        chars, = struct.unpack_from("<I", data, o + 36)
        secs.append({
            "name": name,
            "va": image_base + rva,
            "rva": rva,
            "vsz": vsz,
            "raw_off": raw_off,
            "rsz": rsz,
            "chars": chars,
        })

    def va_bytes(va, length):
        rva = va - image_base
        for s in secs:
            if s["rva"] <= rva < s["rva"] + s["rsz"]:
                off = s["raw_off"] + (rva - s["rva"])
                return data[off:off + length]
        return b""

    def rd32_va(va):
        b = va_bytes(va, 4)
        return struct.unpack_from("<I", b, 0)[0] if len(b) == 4 else None

    exports = []
    if exp_rva and exp_sz:
        eb = va_bytes(image_base + exp_rva, 40)
        if len(eb) == 40:
            n_funcs, = struct.unpack_from("<I", eb, 20)
            aof_rva, = struct.unpack_from("<I", eb, 28)
            for i in range(min(n_funcs, 4096)):
                fn_rva = rd32_va(image_base + aof_rva + i * 4)
                if fn_rva and not (exp_rva <= fn_rva < exp_rva + exp_sz):
                    exports.append(image_base + fn_rva)

    return {
        "data": data,
        "image_base": image_base,
        "entry_va": image_base + oep_rva,
        "secs": secs,
        "exports": exports,
        "va_bytes": va_bytes,
        "rd32_va": rd32_va,
    }


def disassemble_pe(pe_path):
    out = subprocess.check_output(
        ["llvm-objdump", "-d", "--x86-asm-syntax=intel", pe_path],
        text=True,
        errors="replace",
    )
    insns = {}
    last_va = None
    re_insn = re.compile(r"^\s*([0-9a-fA-F]+):\s+((?:[0-9a-fA-F]{2}\s+)+)(.+)$")
    re_cont = re.compile(r"^\s*([0-9a-fA-F]+):\s+((?:[0-9a-fA-F]{2}\s*)+)$")

    for line in out.splitlines():
        m = re_insn.match(line)
        if m:
            va = int(m.group(1), 16)
            raw = bytes.fromhex(m.group(2))
            asm = m.group(3).strip()
            insns[va] = [raw, asm]
            last_va = va
            continue
        mc = re_cont.match(line)
        if mc and last_va is not None:
            c_va = int(mc.group(1), 16)
            prev_raw = insns[last_va][0]
            if last_va + len(prev_raw) == c_va:
                insns[last_va][0] = prev_raw + bytes.fromhex(mc.group(2))
                continue
        last_va = None

    # Convert to tuple (size, raw, asm)
    return {va: (len(v[0]), v[0], v[1]) for va, v in insns.items()}


def parse_asm(asm):
    # Strip trailing "# comment" and "<label>"
    if "#" in asm:
        asm = asm.split("#", 1)[0].strip()
    asm = re.sub(r"\s+<[^>]*>", "", asm).strip()
    parts = asm.split(None, 1)
    if not parts:
        return "", []
    mnem = parts[0].lower()
    ops = []
    if len(parts) > 1:
        # Handle prefixes like "rep\t\tmovsd ..."
        if mnem in ("rep", "repe", "repz", "repne", "repnz", "lock"):
            sub_parts = parts[1].strip().split(None, 1)
            if sub_parts:
                mnem = mnem + " " + sub_parts[0].lower()
                rest = sub_parts[1] if len(sub_parts) > 1 else ""
            else:
                rest = ""
        else:
            rest = parts[1]
        if rest:
            ops = [o.strip() for o in rest.split(",")]
    return mnem, ops


def parse_target_imm(op):
    op = op.strip()
    try:
        if op.startswith("0x") or op.startswith("-0x"):
            return int(op, 16) & 0xFFFFFFFF
        return int(op, 0) & 0xFFFFFFFF
    except ValueError:
        return None


def scan_rdata_ptrs(pe_info, insns, text_start, text_end):
    seeds = set()
    prologue_bytes = (
        b"\x55\x8b\xec",
        b"\x55\x89\xe5",
        b"\x83\xec",
        b"\x81\xec",
        b"\x6a\xff\x68",
        b"\x53\x56",
        b"\x53\x57",
        b"\x56\x57",
        b"\x55\x57\x56",
        b"\x55\x53",
    )
    data = pe_info["data"]
    img_base = pe_info["image_base"]
    sec_by_va = [(s["va"], s["rsz"], s["raw_off"]) for s in pe_info["secs"]]

    def va_to_raw(va_q):
        for sva, srsz, sraw in sec_by_va:
            if sva <= va_q < sva + srsz:
                return sraw + (va_q - sva)
        return None

    for s in pe_info["secs"]:
        if s["name"] not in (".rdata", ".data"):
            continue
        raw_start = s["raw_off"]
        raw_end = min(len(data), raw_start + s["rsz"])
        for off in range(raw_start, raw_end - 3, 4):
            val, = struct.unpack_from("<I", data, off)
            if text_start <= val < text_end and val in insns:
                raw = insns[val][1]
                if any(raw.startswith(p) for p in prologue_bytes):
                    seeds.add(val)
                    continue
                if s["name"] == ".rdata":
                    ro = va_to_raw(val)
                    if ro and ro > 0 and data[ro - 1] in (0xC3, 0xCC, 0x90):
                        seeds.add(val)
    return seeds


def discover_functions_and_cfgs(pe_info, insns, initial_seeds):
    text_secs = [s for s in pe_info["secs"] if s["name"] == ".text"]
    if not text_secs:
        return {}, set()
    text_start = text_secs[0]["va"]
    text_end = text_start + text_secs[0]["vsz"]

    work = set(s for s in initial_seeds if s in insns and text_start <= s < text_end)
    work.add(pe_info["entry_va"])
    for exp in pe_info["exports"]:
        if exp in insns:
            work.add(exp)
    work.update(scan_rdata_ptrs(pe_info, insns, text_start, text_end))

    all_seeds = set(work)
    visited_seeds = set()
    func_blocks = {}  # seed_va -> (sorted_bb_list, bb_insns_map, all_targets)

    re_jtab = re.compile(r"dword ptr \[([a-z0-9]+)\s*\*\s*4\s*([+-]\s*0x[0-9a-f]+)\]")

    def trace_func(seed_va):
        bb_starts = {seed_va}
        bb_queue = [seed_va]
        seen_bb = set()
        insns_in_fn = {}
        new_calls = set()
        intra_targets = set()

        while bb_queue:
            bva = bb_queue.pop(0)
            if bva in seen_bb or bva not in insns:
                continue
            seen_bb.add(bva)
            cur = bva
            steps = 0
            while cur in insns and steps < 20000:
                steps += 1
                sz, raw, asm = insns[cur]
                if cur in insns_in_fn and cur != bva:
                    break
                insns_in_fn[cur] = (sz, raw, asm)
                mnem, ops = parse_asm(asm)
                nxt = cur + sz

                if mnem == "call" and ops:
                    t = parse_target_imm(ops[0])
                    if t is not None and t in insns and text_start <= t < text_end:
                        new_calls.add(t)
                    cur = nxt
                    continue

                if mnem == "jmp":
                    if ops:
                        t = parse_target_imm(ops[0])
                        if t is not None:
                            if t in insns and (seed_va <= t < min(text_end, seed_va + 0x20000) or t not in all_seeds):
                                # Heuristic: stay intra-function unless t is an explicit other function seed
                                if t not in all_seeds or t == seed_va:
                                    intra_targets.add(t)
                                    bb_starts.add(t)
                                    bb_queue.append(t)
                        else:
                            # Check switch table jmp dword ptr [reg*4 + disp32]
                            m = re_jtab.search(ops[0].lower())
                            if m:
                                disp = int(m.group(2).replace(" ", ""), 16) & 0xFFFFFFFF
                                for k in range(128):
                                    entry = pe_info["rd32_va"](disp + k * 4)
                                    if entry is None or entry not in insns:
                                        break
                                    if not (seed_va <= entry < min(text_end, seed_va + 0x20000)):
                                        break
                                    if entry in all_seeds and entry != seed_va:
                                        break
                                    intra_targets.add(entry)
                                    bb_starts.add(entry)
                                    bb_queue.append(entry)
                    break

                if (mnem.startswith("j") and mnem[1:] in CC_MAP) or mnem in ("jecxz", "loop", "loope", "loopne"):
                    if ops:
                        t = parse_target_imm(ops[0])
                        if t is not None and t in insns and t not in all_seeds:
                            intra_targets.add(t)
                            bb_starts.add(t)
                            bb_queue.append(t)
                    bb_starts.add(nxt)
                    bb_queue.append(nxt)
                    break

                if mnem in ("ret", "retf", "iretd", "int3", "ud2", "hlt", "<unknown>"):
                    break

                cur = nxt

        return sorted(b for b in bb_starts if b in insns_in_fn), insns_in_fn, intra_targets, new_calls

    while work:
        seed = work.pop()
        if seed in visited_seeds or seed not in insns:
            continue
        visited_seeds.add(seed)
        bbs, fn_insns, intra, calls = trace_func(seed)
        if bbs:
            func_blocks[seed] = (bbs, fn_insns, intra)
            for cva in calls:
                if cva not in all_seeds:
                    all_seeds.add(cva)
                    work.add(cva)

    return func_blocks, all_seeds


# ---------------------------------------------------------------------------
# Operand & C Code Emission
# ---------------------------------------------------------------------------

def reg_bits(reg):
    r = reg.lower()
    if r in REG32:
        return 32, f"c->{r}", ""
    if r in REG16:
        r32 = REG32[REG16.index(r)]
        return 16, f"((uint16_t)c->{r32})", r32
    if r in REG8L:
        r32 = REG32[REG8L.index(r)]
        return 8, f"((uint8_t)c->{r32})", r32
    if r in REG8H:
        r32 = REG32[REG8H.index(r)]
        return 8, f"((uint8_t)(c->{r32} >> 8))", r32
    return 0, None, None


def reg_write_expr(reg, val_expr):
    r = reg.lower()
    if r in REG32:
        return f"c->{r} = (uint32_t)({val_expr});"
    if r in REG16:
        r32 = REG32[REG16.index(r)]
        return f"c->{r32} = (c->{r32} & 0xFFFF0000u) | ((uint32_t)(uint16_t)({val_expr}));"
    if r in REG8L:
        r32 = REG32[REG8L.index(r)]
        return f"c->{r32} = (c->{r32} & 0xFFFFFF00u) | ((uint32_t)(uint8_t)({val_expr}));"
    if r in REG8H:
        r32 = REG32[REG8H.index(r)]
        return f"c->{r32} = (c->{r32} & 0xFFFF00FFu) | (((uint32_t)(uint8_t)({val_expr})) << 8);"
    raise ValueError(f"Unknown reg {reg}")


def parse_mem_expr(op_str):
    """Parse '[...]' or 'seg:[...]' with optional '<size> ptr' prefix.
    Returns (size_bits_or_0, seg, addr_c_expr) or None."""
    s = op_str.strip()
    bits = 0
    for kw, b in MEM_SIZE_BITS.items():
        prefix = kw + " ptr "
        if s.lower().startswith(prefix):
            bits = b
            s = s[len(prefix):].strip()
            break
    seg = ""
    if re.match(r"^[cdefgs]s:\[", s.lower()):
        seg = s[:2].lower()
        s = s[3:].strip()
    if not (s.startswith("[") and s.endswith("]")):
        return None
    inner = s[1:-1].strip()
    if not inner:
        return bits, seg, "0u"

    # Normalize "+ -" -> "-" and tokenize on top-level +/-
    inner = inner.replace(" ", "")
    # Split retaining leading sign
    terms = re.findall(r"[+-]?[^+-]+", inner)
    c_parts = []
    for t in terms:
        sign = ""
        body = t
        if body[0] in "+-":
            sign = body[0]
            body = body[1:]
        if "*" in body:
            lhs, rhs = body.split("*", 1)
            if lhs in REG32:
                term_c = f"(c->{lhs} * {rhs}u)"
            elif rhs in REG32:
                term_c = f"(c->{rhs} * {lhs}u)"
            else:
                return None
        elif body in REG32:
            term_c = f"c->{body}"
        else:
            try:
                val = int(body, 0)
            except ValueError:
                return None
            if sign == "-":
                val = (-val) & 0xFFFFFFFF
                sign = "+"
            term_c = f"0x{val:x}u"
        if not c_parts:
            c_parts.append(term_c if sign != "-" else f"(0u - {term_c})")
        else:
            c_parts.append(f"{sign} {term_c}")

    expr = " ".join(c_parts)
    if seg == "fs":
        expr = f"(c->teb_va + ({expr}))"
    return bits, seg, f"(uint32_t)({expr})"


def parse_xmm_reg(op):
    op = op.strip().lower()
    if re.match(r"^xmm[0-7]$", op):
        return int(op[3:])
    return None


def parse_st_reg(op):
    op = op.strip().lower()
    if op == "st":
        return 0
    m = re.match(r"^st\(([0-7])\)$", op)
    if m:
        return int(m.group(1))
    return None


def parse_operand(op):
    op = op.strip()
    low = op.lower()
    if low in ALL_REGS:
        b, rd, _ = reg_bits(low)
        return ("reg", b, low, rd)
    x = parse_xmm_reg(low)
    if x is not None:
        return ("xmm", 128, x, f"c->xmm[{x}]")
    st = parse_st_reg(low)
    if st is not None:
        return ("st", 80, st, f"ZC_ST(c, {st})")
    mem = parse_mem_expr(op)
    if mem is not None:
        return ("mem", mem[0], mem[1], mem[2])
    imm = parse_target_imm(op)
    if imm is not None:
        return ("imm", 0, imm, f"0x{imm:x}u")
    return ("other", 0, op, op)


def read_op_c(parsed, force_bits=None):
    kind = parsed[0]
    bits = force_bits or parsed[1] or 32
    if kind == "reg":
        return parsed[3]
    if kind == "imm":
        val = parsed[2]
        if bits == 8:
            return f"((uint8_t)0x{val & 0xFF:x}u)"
        if bits == 16:
            return f"((uint16_t)0x{val & 0xFFFF:x}u)"
        return f"0x{val:x}u"
    if kind == "mem":
        addr = parsed[3]
        if bits == 8:
            return f"zc_rd8(c->mem, {addr})"
        if bits == 16:
            return f"zc_rd16(c->mem, {addr})"
        if bits == 32:
            return f"zc_rd32(c->mem, {addr})"
        if bits == 64:
            return f"zc_rd64(c->mem, {addr})"
    raise ValueError(f"Cannot read integer op: {parsed}")


def read_op_c_addr(parsed, addr_var, force_bits=None):
    if parsed[0] == "mem":
        bits = force_bits or parsed[1] or 32
        if bits == 8:
            return f"zc_rd8(c->mem, {addr_var})"
        if bits == 16:
            return f"zc_rd16(c->mem, {addr_var})"
        if bits == 32:
            return f"zc_rd32(c->mem, {addr_var})"
        if bits == 64:
            return f"zc_rd64(c->mem, {addr_var})"
    return read_op_c(parsed, force_bits)


def write_op_c_addr(parsed, addr_var, val_expr, force_bits=None):
    kind = parsed[0]
    bits = force_bits or parsed[1] or 32
    if kind == "reg":
        return reg_write_expr(parsed[2], val_expr)
    if kind == "mem":
        if bits == 8:
            return f"zc_wr8(c->mem, {addr_var}, (uint8_t)({val_expr}));"
        if bits == 16:
            return f"zc_wr16(c->mem, {addr_var}, (uint16_t)({val_expr}));"
        if bits == 32:
            return f"zc_wr32(c->mem, {addr_var}, (uint32_t)({val_expr}));"
        if bits == 64:
            return f"zc_wr64(c->mem, {addr_var}, (uint64_t)({val_expr}));"
    raise ValueError(f"Cannot write op: {parsed}")


def infer_int_bits(ops_p):
    for p in ops_p:
        if p[0] in ("reg", "mem") and p[1] in (8, 16, 32):
            return p[1]
    return 32


def rd_fp_mem_c(p):
    b = p[1]
    addr = p[3]
    if b == 32:
        return f"((double)zc_rdf32(c->mem, {addr}))"
    if b == 64:
        return f"zc_rdf64(c->mem, {addr})"
    if b == 80:
        return f"zc_fpu_rd80(c->mem, {addr})"
    raise ValueError(f"Unsupported fp mem bits {b}")


def wr_fp_mem_c(p, val_expr):
    b = p[1]
    addr = p[3]
    if b == 32:
        return f"zc_wrf32(c->mem, {addr}, (float)({val_expr}));"
    if b == 64:
        return f"zc_wrf64(c->mem, {addr}, (double)({val_expr}));"
    if b == 80:
        return f"zc_fpu_wr80(c->mem, {addr}, (double)({val_expr}));"
    raise ValueError(f"Unsupported fp mem bits {b}")


def rd_fi_mem_c(p):
    b = p[1]
    addr = p[3]
    if b == 16:
        return f"((double)(int16_t)zc_rd16(c->mem, {addr}))"
    if b == 32:
        return f"((double)(int32_t)zc_rd32(c->mem, {addr}))"
    if b == 64:
        return f"((double)(int64_t)zc_rd64(c->mem, {addr}))"
    raise ValueError(f"Unsupported fi mem bits {b}")


def emit_call_c(target_expr, next_va, direct_fn_sym=None, direct_va=None):
    lines = [
        f"uint32_t _se = c->esp; zc_push32(c, 0x{next_va:x}u);"
    ]
    if direct_fn_sym is not None and direct_va is not None:
        lines.append(
            f"if (__builtin_expect(!c->arena->dirty_page[0x{direct_va:x}u >> 12] && "
            f"!g_zc_hook_pages[0x{direct_va:x}u >> 12], 1)) {{ "
            f"c->eip = 0x{direct_va:x}u; {direct_fn_sym}(c); }} "
            f"else {{ c->eip = 0x{direct_va:x}u; }}"
        )
        lines.append(
            f"if (__builtin_expect(!c->stop_flag && !c->fault_code && "
            f"c->eip != 0x{next_va:x}u && c->esp < _se, 0)) {{ "
            f"zc_call_va(c, c->eip, 0x{next_va:x}u, _se); }}"
        )
    else:
        lines.append(f"zc_call_va(c, {target_expr}, 0x{next_va:x}u, _se);")
    lines.append(
        f"if (__builtin_expect(c->stop_flag || c->fault_code || "
        f"c->eip != 0x{next_va:x}u, 0)) return;"
    )
    return "{ " + " ".join(lines) + " }"


def translate_insn(va, sz, raw, asm, all_seeds, intra_targets, fn_sym_prefix):
    mnem, ops = parse_asm(asm)
    nxt = va + sz
    p = [parse_operand(o) for o in ops]

    try:
        # ---- Control Flow ----
        if mnem == "nop" or mnem == "wait" or mnem == "lock" or mnem == "pause":
            return None  # falls through cleanly

        if mnem == "ret":
            imm = p[0][2] if p and p[0][0] == "imm" else 0
            return f"c->eip = zc_pop32(c); c->esp += 0x{imm:x}u; return;"

        if mnem == "call":
            if p and p[0][0] == "imm":
                t = p[0][2]
                if t in all_seeds:
                    return emit_call_c(f"0x{t:x}u", nxt, f"{fn_sym_prefix}_{t:08x}", t)
                return emit_call_c(f"0x{t:x}u", nxt)
            if p:
                t_c = read_op_c(p[0], 32)
                return f"{{ uint32_t _tgt = {t_c}; {emit_call_c('_tgt', nxt)} }}"

        if mnem == "jmp":
            if p and p[0][0] == "imm":
                t = p[0][2]
                if t in intra_targets:
                    if t <= va:
                        return f"{{ if (__builtin_expect(c->stop_flag, 0)) {{ c->eip = 0x{t:x}u; return; }} goto L_{t:08x}; }}"
                    return f"goto L_{t:08x};"
                if t in all_seeds:
                    return (
                        f"if (__builtin_expect(!c->arena->dirty_page[0x{t:x}u >> 12] && "
                        f"!g_zc_hook_pages[0x{t:x}u >> 12], 1)) {{ "
                        f"c->eip = 0x{t:x}u; {fn_sym_prefix}_{t:08x}(c); return; }} "
                        f"c->eip = 0x{t:x}u; return;"
                    )
                return f"c->eip = 0x{t:x}u; return;"
            if p:
                t_c = read_op_c(p[0], 32)
                if intra_targets:
                    cases = " ".join(f"case 0x{t:x}u: goto L_{t:08x};" for t in sorted(intra_targets))
                    return f"switch ({t_c}) {{ {cases} default: c->eip = {t_c}; return; }}"
                return f"c->eip = {t_c}; return;"

        def cond_branch(target):
            if target in intra_targets:
                if target <= va:
                    return f"{{ if (__builtin_expect(c->stop_flag, 0)) {{ c->eip = 0x{target:x}u; return; }} goto L_{target:08x}; }}"
                return f"goto L_{target:08x};"
            return f"{{ c->eip = 0x{target:x}u; return; }}"

        if mnem.startswith("j") and mnem[1:] in CC_MAP and p and p[0][0] == "imm":
            cc = CC_MAP[mnem[1:]]
            return f"if (zc_cc(c, {cc})) {cond_branch(p[0][2])}"

        if mnem == "jecxz" and p and p[0][0] == "imm":
            return f"if (c->ecx == 0u) {cond_branch(p[0][2])}"

        if mnem in ("loop", "loope", "loopne") and p and p[0][0] == "imm":
            cond = "c->ecx != 0u"
            if mnem == "loope":
                cond = "(c->ecx != 0u && c->zf)"
            elif mnem == "loopne":
                cond = "(c->ecx != 0u && !c->zf)"
            return f"c->ecx--; if ({cond}) {cond_branch(p[0][2])}"

        if mnem.startswith("set") and mnem[3:] in CC_MAP and len(p) == 1:
            cc = CC_MAP[mnem[3:]]
            if p[0][0] == "mem":
                return f"zc_wr8(c->mem, {p[0][3]}, (uint8_t)zc_cc(c, {cc}));"
            return reg_write_expr(p[0][2], f"(uint8_t)zc_cc(c, {cc})")

        if mnem.startswith("cmov") and mnem[4:] in CC_MAP and len(p) == 2:
            cc = CC_MAP[mnem[4:]]
            bits = infer_int_bits(p)
            v = read_op_c(p[1], bits)
            return f"if (zc_cc(c, {cc})) {{ {reg_write_expr(p[0][2], v)} }}"

        # ---- Stack & Data Movement ----
        if mnem == "push" and len(p) == 1:
            if p[0][0] == "imm":
                return f"zc_push32(c, 0x{p[0][2]:x}u);"
            if p[0][0] == "reg" and p[0][1] == 32:
                return f"zc_push32(c, c->{p[0][2]});"
            if p[0][0] == "mem" and (p[0][1] in (0, 32)):
                return f"zc_push32(c, zc_rd32(c->mem, {p[0][3]}));"
            if p[0][1] == 16:
                v = read_op_c(p[0], 16)
                return f"c->esp -= 2u; zc_wr16(c->mem, c->esp, {v});"

        if mnem == "pop" and len(p) == 1:
            if p[0][0] == "reg" and p[0][1] == 32:
                return f"c->{p[0][2]} = zc_pop32(c);"
            if p[0][0] == "mem" and (p[0][1] in (0, 32)):
                return f"{{ uint32_t _pv = zc_pop32(c); uint32_t _pa = {p[0][3]}; zc_wr32(c->mem, _pa, _pv); }}"
            if p[0][1] == 16:
                return f"{{ uint16_t _pv = zc_rd16(c->mem, c->esp); c->esp += 2u; {write_op_c_addr(p[0], p[0][3] if p[0][0]=='mem' else '', '_pv', 16)} }}"

        if mnem == "leave":
            return "c->esp = c->ebp; c->ebp = zc_pop32(c);"

        if mnem == "pushfd":
            return "zc_push32(c, zc_pack_eflags(c));"
        if mnem == "popfd":
            return "zc_unpack_eflags(c, zc_pop32(c));"
        if mnem in ("pusha", "pushal"):
            return (
                "{ uint32_t _oe = c->esp; zc_push32(c, c->eax); zc_push32(c, c->ecx); "
                "zc_push32(c, c->edx); zc_push32(c, c->ebx); zc_push32(c, _oe); "
                "zc_push32(c, c->ebp); zc_push32(c, c->esi); zc_push32(c, c->edi); }"
            )
        if mnem in ("popa", "popal"):
            return (
                "c->edi = zc_pop32(c); c->esi = zc_pop32(c); c->ebp = zc_pop32(c); "
                "c->esp += 4u; c->ebx = zc_pop32(c); c->edx = zc_pop32(c); "
                "c->ecx = zc_pop32(c); c->eax = zc_pop32(c);"
            )

        if mnem == "mov" and len(p) == 2:
            bits = infer_int_bits(p)
            src = read_op_c(p[1], bits)
            if p[0][0] == "mem":
                return write_op_c_addr(p[0], p[0][3], src, bits)
            return reg_write_expr(p[0][2], src)

        if mnem == "movzx" and len(p) == 2:
            db = p[0][1] or 32
            sb = p[1][1] or 8
            src = read_op_c(p[1], sb)
            return reg_write_expr(p[0][2], f"(uint{db}_t)(uint{sb}_t)({src})")

        if mnem == "movsx" and len(p) == 2:
            db = p[0][1] or 32
            sb = p[1][1] or 8
            src = read_op_c(p[1], sb)
            return reg_write_expr(p[0][2], f"(uint{db}_t)(int{db}_t)(int{sb}_t)({src})")

        if mnem == "lea" and len(p) == 2 and p[1][0] == "mem":
            return reg_write_expr(p[0][2], p[1][3])

        if mnem == "xchg" and len(p) == 2:
            bits = infer_int_bits(p)
            if p[0][0] == "reg" and p[1][0] == "reg":
                return (
                    f"{{ uint{bits}_t _t = {p[0][3]}; "
                    f"{reg_write_expr(p[0][2], p[1][3])} "
                    f"{reg_write_expr(p[1][2], '_t')} }}"
                )
            mp, rp = (p[0], p[1]) if p[0][0] == "mem" else (p[1], p[0])
            return (
                f"{{ uint32_t _a = {mp[3]}; uint{bits}_t _m = {read_op_c_addr(mp, '_a', bits)}; "
                f"{write_op_c_addr(mp, '_a', rp[3], bits)} {reg_write_expr(rp[2], '_m')} }}"
            )

        if mnem == "cmpxchg" and len(p) == 2:
            bits = infer_int_bits(p)
            acc = "c->eax" if bits == 32 else ("((uint16_t)c->eax)" if bits == 16 else "((uint8_t)c->eax)")
            acc_reg = "eax" if bits == 32 else ("ax" if bits == 16 else "al")
            src = read_op_c(p[1], bits)
            if p[0][0] == "mem":
                return (
                    f"{{ uint32_t _a = {p[0][3]}; uint{bits}_t _d = {read_op_c_addr(p[0], '_a', bits)}; "
                    f"zc_sub{bits}(c, {acc}, _d); "
                    f"if ({acc} == _d) {{ {write_op_c_addr(p[0], '_a', src, bits)} }} "
                    f"else {{ {reg_write_expr(acc_reg, '_d')} }} }}"
                )
            return (
                f"{{ uint{bits}_t _d = {p[0][3]}; zc_sub{bits}(c, {acc}, _d); "
                f"if ({acc} == _d) {{ {reg_write_expr(p[0][2], src)} }} "
                f"else {{ {reg_write_expr(acc_reg, '_d')} }} }}"
            )

        if mnem == "xadd" and len(p) == 2:
            bits = infer_int_bits(p)
            if p[0][0] == "mem":
                return (
                    f"{{ uint32_t _a = {p[0][3]}; uint{bits}_t _d = {read_op_c_addr(p[0], '_a', bits)}; "
                    f"uint{bits}_t _s = {p[1][3]}; uint{bits}_t _r = zc_add{bits}(c, _d, _s); "
                    f"{write_op_c_addr(p[0], '_a', '_r', bits)} {reg_write_expr(p[1][2], '_d')} }}"
                )
            return (
                f"{{ uint{bits}_t _d = {p[0][3]}; uint{bits}_t _s = {p[1][3]}; "
                f"uint{bits}_t _r = zc_add{bits}(c, _d, _s); "
                f"{reg_write_expr(p[0][2], '_r')} {reg_write_expr(p[1][2], '_d')} }}"
            )

        if mnem == "bswap" and len(p) == 1 and p[0][0] == "reg":
            return f"c->{p[0][2]} = zc_bswap32(c->{p[0][2]});"

        # ---- Binary ALU ----
        alu_bin = {"add": "add", "adc": "adc", "sub": "sub", "sbb": "sbb", "and": "and", "or": "or", "xor": "xor"}
        if mnem in alu_bin and len(p) == 2:
            fn = alu_bin[mnem]
            bits = infer_int_bits(p)
            if mnem == "xor" and p[0][0] == "reg" and p[1][0] == "reg" and p[0][2] == p[1][2] and bits == 32:
                return f"c->{p[0][2]} = 0u; c->cf = 0; c->of = 0; c->af = 0; c->zf = 1; c->sf = 0; c->pf = 1;"
            src = read_op_c(p[1], bits)
            if p[0][0] == "mem":
                return (
                    f"{{ uint32_t _a = {p[0][3]}; uint{bits}_t _d = {read_op_c_addr(p[0], '_a', bits)}; "
                    f"uint{bits}_t _r = zc_{fn}{bits}(c, _d, {src}); {write_op_c_addr(p[0], '_a', '_r', bits)} }}"
                )
            return f"{{ uint{bits}_t _r = zc_{fn}{bits}(c, {p[0][3]}, {src}); {reg_write_expr(p[0][2], '_r')} }}"

        if mnem == "cmp" and len(p) == 2:
            bits = infer_int_bits(p)
            return f"zc_sub{bits}(c, {read_op_c(p[0], bits)}, {read_op_c(p[1], bits)});"

        if mnem == "test" and len(p) == 2:
            bits = infer_int_bits(p)
            return f"zc_and{bits}(c, {read_op_c(p[0], bits)}, {read_op_c(p[1], bits)});"

        if mnem in ("inc", "dec") and len(p) == 1:
            bits = p[0][1] or 32
            if p[0][0] == "mem":
                return (
                    f"{{ uint32_t _a = {p[0][3]}; uint{bits}_t _r = zc_{mnem}{bits}(c, {read_op_c_addr(p[0], '_a', bits)}); "
                    f"{write_op_c_addr(p[0], '_a', '_r', bits)} }}"
                )
            return f"{{ uint{bits}_t _r = zc_{mnem}{bits}(c, {p[0][3]}); {reg_write_expr(p[0][2], '_r')} }}"

        if mnem == "not" and len(p) == 1:
            bits = p[0][1] or 32
            if p[0][0] == "mem":
                rd_m = read_op_c_addr(p[0], "_a", bits)
                return (
                    f"{{ uint32_t _a = {p[0][3]}; "
                    f"{write_op_c_addr(p[0], '_a', f'(~{rd_m})', bits)} }}"
                )
            return reg_write_expr(p[0][2], f"(~{p[0][3]})")

        if mnem == "neg" and len(p) == 1:
            bits = p[0][1] or 32
            if p[0][0] == "mem":
                return (
                    f"{{ uint32_t _a = {p[0][3]}; uint{bits}_t _d = {read_op_c_addr(p[0], '_a', bits)}; "
                    f"uint{bits}_t _r = zc_sub{bits}(c, 0u, _d); c->cf = (_d != 0); "
                    f"{write_op_c_addr(p[0], '_a', '_r', bits)} }}"
                )
            return f"{{ uint{bits}_t _d = {p[0][3]}; uint{bits}_t _r = zc_sub{bits}(c, 0u, _d); c->cf = (_d != 0); {reg_write_expr(p[0][2], '_r')} }}"

        # ---- Shifts & Rotates ----
        shift_ops = {"shl": "shl", "sal": "shl", "shr": "shr", "sar": "sar", "rol": "rol", "ror": "ror"}
        if mnem in shift_ops and 1 <= len(p) <= 2:
            fn = shift_ops[mnem]
            bits = p[0][1] or 32
            cnt = read_op_c(p[1], 8) if len(p) == 2 else "1u"
            if p[0][0] == "mem":
                return (
                    f"{{ uint32_t _a = {p[0][3]}; uint{bits}_t _r = zc_{fn}{bits}(c, {read_op_c_addr(p[0], '_a', bits)}, {cnt}); "
                    f"{write_op_c_addr(p[0], '_a', '_r', bits)} }}"
                )
            return f"{{ uint{bits}_t _r = zc_{fn}{bits}(c, {p[0][3]}, {cnt}); {reg_write_expr(p[0][2], '_r')} }}"

        if mnem in ("rcl", "rcr") and 1 <= len(p) <= 2:
            bits = p[0][1] or 32
            cnt = read_op_c(p[1], 8) if len(p) == 2 else "1u"
            if bits == 32:
                if p[0][0] == "mem":
                    return (
                        f"{{ uint32_t _a = {p[0][3]}; uint32_t _r = zc_{mnem}32(c, zc_rd32(c->mem, _a), {cnt}); "
                        f"zc_wr32(c->mem, _a, _r); }}"
                    )
                return f"c->{p[0][2]} = zc_{mnem}32(c, c->{p[0][2]}, {cnt});"

        if mnem in ("shld", "shrd") and len(p) == 3:
            bits = p[0][1] or 32
            if bits in (16, 32):
                src = read_op_c(p[1], bits)
                cnt = read_op_c(p[2], 8)
                if p[0][0] == "mem":
                    return (
                        f"{{ uint32_t _a = {p[0][3]}; uint{bits}_t _r = zc_{mnem}{bits}(c, {read_op_c_addr(p[0], '_a', bits)}, {src}, {cnt}); "
                        f"{write_op_c_addr(p[0], '_a', '_r', bits)} }}"
                    )
                return f"{{ uint{bits}_t _r = zc_{mnem}{bits}(c, {p[0][3]}, {src}, {cnt}); {reg_write_expr(p[0][2], '_r')} }}"

        # ---- Mul / Div / Sign Extend ----
        if mnem == "cdq":
            return "c->edx = ((int32_t)c->eax < 0) ? 0xFFFFFFFFu : 0u;"
        if mnem == "cwde":
            return "c->eax = (uint32_t)(int32_t)(int16_t)c->eax;"
        if mnem == "cbw":
            return "c->eax = (c->eax & 0xFFFF0000u) | (uint16_t)(int16_t)(int8_t)c->eax;"
        if mnem == "cwd":
            return "c->edx = (c->edx & 0xFFFF0000u) | (((int16_t)c->eax < 0) ? 0xFFFFu : 0u);"

        if mnem == "mul" and len(p) == 1:
            bits = p[0][1] or 32
            op = read_op_c(p[0], bits)
            if bits == 32:
                return "{ uint64_t _p = (uint64_t)c->eax * (uint64_t)(" + op + "); c->eax = (uint32_t)_p; c->edx = (uint32_t)(_p >> 32); c->cf = c->of = (c->edx != 0); }"
            if bits == 16:
                return "{ uint32_t _p = (uint32_t)(uint16_t)c->eax * (uint32_t)(uint16_t)(" + op + "); c->eax = (c->eax & 0xFFFF0000u) | (_p & 0xFFFFu); c->edx = (c->edx & 0xFFFF0000u) | (_p >> 16); c->cf = c->of = ((_p >> 16) != 0); }"
            if bits == 8:
                return "{ uint16_t _p = (uint16_t)(uint8_t)c->eax * (uint16_t)(uint8_t)(" + op + "); c->eax = (c->eax & 0xFFFF0000u) | _p; c->cf = c->of = ((_p >> 8) != 0); }"

        if mnem == "imul":
            if len(p) == 1:
                bits = p[0][1] or 32
                op = read_op_c(p[0], bits)
                if bits == 32:
                    return "{ int64_t _p = (int64_t)(int32_t)c->eax * (int64_t)(int32_t)(" + op + "); c->eax = (uint32_t)_p; c->edx = (uint32_t)((uint64_t)_p >> 32); c->cf = c->of = (_p != (int64_t)(int32_t)c->eax); }"
                if bits == 16:
                    return "{ int32_t _p = (int32_t)(int16_t)c->eax * (int32_t)(int16_t)(" + op + "); c->eax = (c->eax & 0xFFFF0000u) | ((uint16_t)_p); c->edx = (c->edx & 0xFFFF0000u) | ((uint16_t)((uint32_t)_p >> 16)); c->cf = c->of = (_p != (int32_t)(int16_t)_p); }"
                if bits == 8:
                    return "{ int16_t _p = (int16_t)(int8_t)c->eax * (int16_t)(int8_t)(" + op + "); c->eax = (c->eax & 0xFFFF0000u) | ((uint16_t)_p); c->cf = c->of = (_p != (int16_t)(int8_t)_p); }"
            if len(p) == 2:
                bits = p[0][1] or 32
                return f"{{ uint{bits}_t _r = zc_imul{bits}(c, (int{bits}_t){p[0][3]}, (int{bits}_t){read_op_c(p[1], bits)}); {reg_write_expr(p[0][2], '_r')} }}"
            if len(p) == 3:
                bits = p[0][1] or 32
                return f"{{ uint{bits}_t _r = zc_imul{bits}(c, (int{bits}_t){read_op_c(p[1], bits)}, (int{bits}_t){read_op_c(p[2], bits)}); {reg_write_expr(p[0][2], '_r')} }}"

        if mnem in ("div", "idiv") and len(p) == 1:
            bits = p[0][1] or 32
            op = read_op_c(p[0], bits)
            if bits == 32:
                if mnem == "div":
                    return "{ uint32_t _d = " + op + "; if (_d == 0u) { c->eip = 0x" + f"{va:x}" + "u; return; } uint64_t _n = ((uint64_t)c->edx << 32) | c->eax; c->eax = (uint32_t)(_n / _d); c->edx = (uint32_t)(_n % _d); }"
                return "{ int32_t _d = (int32_t)(" + op + "); if (_d == 0) { c->eip = 0x" + f"{va:x}" + "u; return; } int64_t _n = ((int64_t)(int32_t)c->edx << 32) | (uint64_t)c->eax; c->eax = (uint32_t)(_n / _d); c->edx = (uint32_t)(_n % _d); }"
            if bits == 16:
                if mnem == "div":
                    return "{ uint16_t _d = (uint16_t)(" + op + "); if (_d == 0u) { c->eip = 0x" + f"{va:x}" + "u; return; } uint32_t _n = ((c->edx & 0xFFFFu) << 16) | (c->eax & 0xFFFFu); c->eax = (c->eax & 0xFFFF0000u) | ((uint16_t)(_n / _d)); c->edx = (c->edx & 0xFFFF0000u) | ((uint16_t)(_n % _d)); }"
                return "{ int16_t _d = (int16_t)(" + op + "); if (_d == 0) { c->eip = 0x" + f"{va:x}" + "u; return; } int32_t _n = (int32_t)(((c->edx & 0xFFFFu) << 16) | (c->eax & 0xFFFFu)); c->eax = (c->eax & 0xFFFF0000u) | ((uint16_t)(_n / _d)); c->edx = (c->edx & 0xFFFF0000u) | ((uint16_t)(_n % _d)); }"
            if bits == 8:
                if mnem == "div":
                    return "{ uint8_t _d = (uint8_t)(" + op + "); if (_d == 0u) { c->eip = 0x" + f"{va:x}" + "u; return; } uint16_t _n = (uint16_t)c->eax; c->eax = (c->eax & 0xFFFF0000u) | ((uint8_t)(_n / _d)) | (((uint16_t)(uint8_t)(_n % _d)) << 8); }"
                return "{ int8_t _d = (int8_t)(" + op + "); if (_d == 0) { c->eip = 0x" + f"{va:x}" + "u; return; } int16_t _n = (int16_t)c->eax; c->eax = (c->eax & 0xFFFF0000u) | ((uint8_t)(_n / _d)) | (((uint16_t)(uint8_t)(_n % _d)) << 8); }"

        # ---- Bit Ops & Flags ----
        if mnem in ("bt", "bts", "btr", "btc") and len(p) == 2:
            bits = p[0][1] or 32
            bit_c = read_op_c(p[1], bits)
            if p[0][0] == "reg":
                m = f"(1u << (({bit_c}) & {bits - 1}))"
                cf = f"c->cf = (({p[0][3]} >> (({bit_c}) & {bits - 1})) & 1u);"
                if mnem == "bt":
                    return cf
                if mnem == "bts":
                    return f"{{ uint32_t _m = {m}; {cf} {reg_write_expr(p[0][2], f'({p[0][3]} | _m)')} }}"
                if mnem == "btr":
                    return f"{{ uint32_t _m = {m}; {cf} {reg_write_expr(p[0][2], f'({p[0][3]} & ~_m)')} }}"
                return f"{{ uint32_t _m = {m}; {cf} {reg_write_expr(p[0][2], f'({p[0][3]} ^ _m)')} }}"
            elif p[0][0] == "mem" and p[1][0] == "imm":
                bidx = p[1][2] & (bits - 1)
                rd_m = read_op_c_addr(p[0], "_a", bits)
                cf = f"c->cf = (({rd_m} >> {bidx}) & 1u);"
                op_mod = ""
                if mnem == "bts": op_mod = f"{write_op_c_addr(p[0], '_a', f'({rd_m} | (1u << {bidx}))', bits)}"
                elif mnem == "btr": op_mod = f"{write_op_c_addr(p[0], '_a', f'({rd_m} & ~(1u << {bidx}))', bits)}"
                elif mnem == "btc": op_mod = f"{write_op_c_addr(p[0], '_a', f'({rd_m} ^ (1u << {bidx}))', bits)}"
                return f"{{ uint32_t _a = {p[0][3]}; {cf} {op_mod} }}"

        if mnem in ("bsf", "bsr", "tzcnt") and len(p) == 2 and p[0][0] == "reg":
            fn = "bsf32" if mnem in ("bsf", "tzcnt") else "bsr32"
            return f"c->{p[0][2]} = zc_{fn}(c, {read_op_c(p[1], 32)}, c->{p[0][2]});"

        if mnem == "clc": return "c->cf = 0;"
        if mnem == "stc": return "c->cf = 1;"
        if mnem == "cmc": return "c->cf ^= 1;"
        if mnem == "cld": return "c->df = 0;"
        if mnem == "std": return "c->df = 1;"
        if mnem == "sahf":
            return (
                "{ uint8_t _ah = (uint8_t)(c->eax >> 8); "
                "c->cf = (_ah >> 0) & 1u; c->pf = (_ah >> 2) & 1u; "
                "c->af = (_ah >> 4) & 1u; c->zf = (_ah >> 6) & 1u; c->sf = (_ah >> 7) & 1u; }"
            )
        if mnem == "lahf":
            return (
                "{ uint8_t _ah = 0x02u | c->cf | (c->pf << 2) | (c->af << 4) | (c->zf << 6) | (c->sf << 7); "
                "c->eax = (c->eax & 0xFFFF00FFu) | ((uint32_t)_ah << 8); }"
            )

        # ---- String Ops (rep / non-rep) ----
        is_rep = mnem.startswith("rep ") or mnem.startswith("repe ") or mnem.startswith("repz ") or mnem.startswith("repne ") or mnem.startswith("repnz ")
        base_str = mnem.split()[-1] if is_rep else mnem
        # Avoid colliding with SSE2 movsd/cmpsd
        is_str_op = base_str in ("movsb", "movsw", "stosb", "stosw", "stosd", "lodsb", "lodsw", "lodsd", "scasb", "scasw", "cmpsb", "cmpsw") or (
            base_str in ("movsd", "cmpsd") and (is_rep or not p or any("es:" in o.lower() for o in ops))
        )
        if is_str_op:
            step_sz = 1 if base_str.endswith("b") else (2 if base_str.endswith("w") else 4)
            bits = step_sz * 8
            op_kind = base_str[:-1]
            dir_expr = "uint32_t _st = c->df ? (uint32_t)-%d : %du;" % (step_sz, step_sz)
            rep_prefix = "repne" if mnem.startswith("repne") or mnem.startswith("repnz") else ("repe" if is_rep else "")

            if op_kind == "stos":
                val = "(uint8_t)c->eax" if bits == 8 else ("(uint16_t)c->eax" if bits == 16 else "c->eax")
                body = f"zc_wr{bits}(c->mem, c->edi, {val}); c->edi += _st;"
                if is_rep:
                    return f"{{ {dir_expr} while (c->ecx) {{ {body} c->ecx--; }} }}"
                return f"{{ {dir_expr} {body} }}"
            if op_kind == "movs":
                body = f"zc_wr{bits}(c->mem, c->edi, zc_rd{bits}(c->mem, c->esi)); c->esi += _st; c->edi += _st;"
                if is_rep:
                    return f"{{ {dir_expr} while (c->ecx) {{ {body} c->ecx--; }} }}"
                return f"{{ {dir_expr} {body} }}"
            if op_kind == "lods":
                body = f"{reg_write_expr('eax' if bits==32 else ('ax' if bits==16 else 'al'), f'zc_rd{bits}(c->mem, c->esi)')} c->esi += _st;"
                if is_rep:
                    return f"{{ {dir_expr} while (c->ecx) {{ {body} c->ecx--; }} }}"
                return f"{{ {dir_expr} {body} }}"
            if op_kind == "scas":
                acc = "(uint8_t)c->eax" if bits == 8 else ("(uint16_t)c->eax" if bits == 16 else "c->eax")
                body = f"zc_sub{bits}(c, {acc}, zc_rd{bits}(c->mem, c->edi)); c->edi += _st;"
                if is_rep:
                    stop = "!c->zf" if rep_prefix == "repe" else "c->zf"
                    return f"{{ {dir_expr} while (c->ecx) {{ {body} c->ecx--; if ({stop}) break; }} }}"
                return f"{{ {dir_expr} {body} }}"
            if op_kind == "cmps":
                body = f"zc_sub{bits}(c, zc_rd{bits}(c->mem, c->esi), zc_rd{bits}(c->mem, c->edi)); c->esi += _st; c->edi += _st;"
                if is_rep:
                    stop = "!c->zf" if rep_prefix == "repe" else "c->zf"
                    return f"{{ {dir_expr} while (c->ecx) {{ {body} c->ecx--; if ({stop}) break; }} }}"
                return f"{{ {dir_expr} {body} }}"

        # ---- x87 FPU ----
        if mnem == "fldz": return "zc_fpu_push(c, 0.0);"
        if mnem == "fld1": return "zc_fpu_push(c, 1.0);"
        if mnem == "fldpi": return "zc_fpu_push(c, 3.14159265358979323846);"
        if mnem == "fldl2e": return "zc_fpu_push(c, 1.44269504088896340736);"
        if mnem == "fldln2": return "zc_fpu_push(c, 0.69314718055994530942);"
        if mnem == "fldlg2": return "zc_fpu_push(c, 0.30102999566398119521);"
        if mnem == "fchs": return "ZC_ST(c, 0) = -ZC_ST(c, 0);"
        if mnem == "fabs": return "ZC_ST(c, 0) = fabs(ZC_ST(c, 0));"
        if mnem == "fsqrt": return "ZC_ST(c, 0) = sqrt(ZC_ST(c, 0));"
        if mnem == "fsin": return "ZC_ST(c, 0) = sin(ZC_ST(c, 0));"
        if mnem == "fcos": return "ZC_ST(c, 0) = cos(ZC_ST(c, 0));"
        if mnem == "fsincos":
            return "{ double _v = ZC_ST(c, 0); ZC_ST(c, 0) = sin(_v); zc_fpu_push(c, cos(_v)); }"
        if mnem == "fptan":
            return "ZC_ST(c, 0) = tan(ZC_ST(c, 0)); zc_fpu_push(c, 1.0);"
        if mnem == "fpatan":
            return "{ double _y = ZC_ST(c, 1), _x = ZC_ST(c, 0); ZC_ST(c, 1) = atan2(_y, _x); zc_fpu_pop(c); }"
        if mnem == "fscale":
            return "ZC_ST(c, 0) = ldexp(ZC_ST(c, 0), (int)trunc(ZC_ST(c, 1)));"
        if mnem == "f2xm1":
            return "ZC_ST(c, 0) = exp2(ZC_ST(c, 0)) - 1.0;"
        if mnem == "fyl2x":
            return "{ double _r = ZC_ST(c, 1) * log2(ZC_ST(c, 0)); zc_fpu_pop(c); ZC_ST(c, 0) = _r; }"
        if mnem == "fprem":
            return "ZC_ST(c, 0) = zc_fpu_fprem(c, ZC_ST(c, 0), ZC_ST(c, 1), 0);"
        if mnem == "fprem1":
            return "ZC_ST(c, 0) = zc_fpu_fprem(c, ZC_ST(c, 0), ZC_ST(c, 1), 1);"
        if mnem == "frndint":
            return "ZC_ST(c, 0) = zc_fpu_round_mode(c, ZC_ST(c, 0));"
        if mnem == "fxam":
            return "zc_fpu_fxam(c, ZC_ST(c, 0));"
        if mnem == "ftst":
            return "zc_fpu_cmp_sw(c, ZC_ST(c, 0), 0.0);"
        if mnem == "fnclex":
            return "c->fpu_sw &= 0x7F00u;"
        if mnem == "fninit":
            return "c->fpu_cw = 0x037Fu; c->fpu_sw = 0; c->fpu_top = 0;"
        if mnem in ("fnstsw", "fstsw") and len(p) == 1:
            if p[0][0] == "reg":
                return reg_write_expr(p[0][2], "zc_fpu_sw_with_top(c)")
            return f"zc_wr16(c->mem, {p[0][3]}, zc_fpu_sw_with_top(c));"
        if mnem in ("fnstcw", "fstcw") and len(p) == 1 and p[0][0] == "mem":
            return f"zc_wr16(c->mem, {p[0][3]}, c->fpu_cw);"
        if mnem == "fldcw" and len(p) == 1 and p[0][0] == "mem":
            return f"c->fpu_cw = zc_rd16(c->mem, {p[0][3]});"

        if mnem == "fld" and len(p) == 1:
            if p[0][0] == "st":
                return f"zc_fpu_push(c, ZC_ST(c, {p[0][2]}));"
            return f"zc_fpu_push(c, {rd_fp_mem_c(p[0])});"

        if mnem == "fild" and len(p) == 1:
            return f"zc_fpu_push(c, {rd_fi_mem_c(p[0])});"

        if mnem in ("fst", "fstp") and len(p) == 1:
            pop = " zc_fpu_pop(c);" if mnem == "fstp" else ""
            if p[0][0] == "st":
                return f"ZC_ST(c, {p[0][2]}) = ZC_ST(c, 0);{pop}"
            return f"{wr_fp_mem_c(p[0], 'ZC_ST(c, 0)')}{pop}"

        if mnem in ("fist", "fistp") and len(p) == 1:
            pop = " zc_fpu_pop(c);" if mnem == "fistp" else ""
            b = p[0][1]
            addr = p[0][3]
            if b == 16: return f"zc_wr16(c->mem, {addr}, (uint16_t)zc_fpu_to_i16(c, ZC_ST(c, 0)));{pop}"
            if b == 32: return f"zc_wr32(c->mem, {addr}, (uint32_t)zc_fpu_to_i32(c, ZC_ST(c, 0)));{pop}"
            if b == 64: return f"zc_wr64(c->mem, {addr}, (uint64_t)zc_fpu_to_i64(c, ZC_ST(c, 0)));{pop}"

        if mnem == "fxch":
            i = p[0][2] if p and p[0][0] == "st" else 1
            return f"{{ double _t = ZC_ST(c, 0); ZC_ST(c, 0) = ZC_ST(c, {i}); ZC_ST(c, {i}) = _t; }}"

        if mnem in ("fadd", "faddp", "fmul", "fmulp", "fsub", "fsubp", "fsubr", "fsubrp",
                    "fdiv", "fdivp", "fdivr", "fdivrp", "fiadd", "fisub", "fisubr", "fimul", "fidiv", "fidivr"):
            pop = mnem.endswith("p")
            base = mnem[:-1] if pop else mnem
            if len(p) == 0:
                p = [("st", 80, 1, "ZC_ST(c, 1)"), ("st", 80, 0, "ZC_ST(c, 0)")]
            if len(p) == 1:
                rhs = rd_fi_mem_c(p[0]) if base.startswith("fi") else rd_fp_mem_c(p[0])
                op_core = base[2:] if base.startswith("fi") else base[1:]
                if op_core == "add": expr = f"ZC_ST(c, 0) += {rhs};"
                elif op_core == "mul": expr = f"ZC_ST(c, 0) *= {rhs};"
                elif op_core == "sub": expr = f"ZC_ST(c, 0) -= {rhs};"
                elif op_core == "subr": expr = f"ZC_ST(c, 0) = {rhs} - ZC_ST(c, 0);"
                elif op_core == "div": expr = f"ZC_ST(c, 0) /= {rhs};"
                elif op_core == "divr": expr = f"ZC_ST(c, 0) = {rhs} / ZC_ST(c, 0);"
                return expr + (" zc_fpu_pop(c);" if pop else "")
            if len(p) == 2 and p[0][0] == "st" and p[1][0] == "st":
                di, si = p[0][2], p[1][2]
                op_core = base[1:]
                if op_core == "add": expr = f"ZC_ST(c, {di}) += ZC_ST(c, {si});"
                elif op_core == "mul": expr = f"ZC_ST(c, {di}) *= ZC_ST(c, {si});"
                elif op_core == "sub": expr = f"ZC_ST(c, {di}) -= ZC_ST(c, {si});"
                elif op_core == "subr": expr = f"ZC_ST(c, {di}) = ZC_ST(c, {si}) - ZC_ST(c, {di});"
                elif op_core == "div": expr = f"ZC_ST(c, {di}) /= ZC_ST(c, {si});"
                elif op_core == "divr": expr = f"ZC_ST(c, {di}) = ZC_ST(c, {si}) / ZC_ST(c, {di});"
                return expr + (" zc_fpu_pop(c);" if pop else "")

        if mnem in ("fcom", "fcomp", "fcompp", "fucom", "fucomp", "fucompp", "ficom", "ficomp"):
            pops = 2 if mnem.endswith("pp") else (1 if mnem.endswith("p") else 0)
            if not p:
                rhs = "ZC_ST(c, 1)"
            elif p[0][0] == "st":
                rhs = f"ZC_ST(c, {p[0][2]})"
            elif mnem.startswith("fi"):
                rhs = rd_fi_mem_c(p[0])
            else:
                rhs = rd_fp_mem_c(p[0])
            res = f"zc_fpu_cmp_sw(c, ZC_ST(c, 0), {rhs});"
            for _ in range(pops):
                res += " zc_fpu_pop(c);"
            return res

        if mnem in ("fcomi", "fcompi", "fucomi", "fucompi"):
            pop = "p" in mnem[3:]
            idx = p[1][2] if len(p) == 2 else (p[0][2] if p else 1)
            return f"zc_fpu_comi(c, ZC_ST(c, 0), ZC_ST(c, {idx}));" + (" zc_fpu_pop(c);" if pop else "")

        fcmov_ccs = {
            "fcmovb": "c->cf", "fcmovnb": "!c->cf",
            "fcmove": "c->zf", "fcmovne": "!c->zf",
            "fcmovbe": "(c->cf || c->zf)", "fcmovnbe": "(!c->cf && !c->zf)",
            "fcmovu": "c->pf", "fcmovnu": "!c->pf",
        }
        if mnem in fcmov_ccs and len(p) == 2 and p[1][0] == "st":
            return f"if ({fcmov_ccs[mnem]}) ZC_ST(c, 0) = ZC_ST(c, {p[1][2]});"

        # ---- SSE / SSE2 ----
        if mnem in ("movdqa", "movdqu", "movups", "movaps", "movupd", "movapd") and len(p) == 2:
            if p[0][0] == "xmm" and p[1][0] == "xmm":
                return f"c->xmm[{p[0][2]}] = c->xmm[{p[1][2]}];"
            if p[0][0] == "xmm" and p[1][0] == "mem":
                return f"memcpy(&c->xmm[{p[0][2]}], c->mem + ({p[1][3]}), 16);"
            if p[0][0] == "mem" and p[1][0] == "xmm":
                return f"memcpy(c->mem + ({p[0][3]}), &c->xmm[{p[1][2]}], 16);"

        if mnem == "movd" and len(p) == 2:
            if p[0][0] == "xmm":
                v = read_op_c(p[1], 32)
                return f"memset(&c->xmm[{p[0][2]}], 0, 16); c->xmm[{p[0][2]}].u32[0] = {v};"
            if p[1][0] == "xmm":
                return write_op_c_addr(p[0], p[0][3] if p[0][0] == "mem" else "", f"c->xmm[{p[1][2]}].u32[0]", 32)

        if mnem == "movq" and len(p) == 2:
            if p[0][0] == "xmm" and p[1][0] == "xmm":
                return f"c->xmm[{p[0][2]}].u64[0] = c->xmm[{p[1][2]}].u64[0]; c->xmm[{p[0][2]}].u64[1] = 0ULL;"
            if p[0][0] == "xmm" and p[1][0] == "mem":
                return f"c->xmm[{p[0][2]}].u64[0] = zc_rd64(c->mem, {p[1][3]}); c->xmm[{p[0][2]}].u64[1] = 0ULL;"
            if p[0][0] == "mem" and p[1][0] == "xmm":
                return f"zc_wr64(c->mem, {p[0][3]}, c->xmm[{p[1][2]}].u64[0]);"

        if mnem == "movss" and len(p) == 2:
            if p[0][0] == "xmm" and p[1][0] == "xmm":
                return f"c->xmm[{p[0][2]}].u32[0] = c->xmm[{p[1][2]}].u32[0];"
            if p[0][0] == "xmm" and p[1][0] == "mem":
                return f"memset(&c->xmm[{p[0][2]}], 0, 16); c->xmm[{p[0][2]}].u32[0] = zc_rd32(c->mem, {p[1][3]});"
            if p[0][0] == "mem" and p[1][0] == "xmm":
                return f"zc_wr32(c->mem, {p[0][3]}, c->xmm[{p[1][2]}].u32[0]);"

        if mnem == "movsd" and len(p) == 2:
            if p[0][0] == "xmm" and p[1][0] == "xmm":
                return f"c->xmm[{p[0][2]}].u64[0] = c->xmm[{p[1][2]}].u64[0];"
            if p[0][0] == "xmm" and p[1][0] == "mem":
                return f"c->xmm[{p[0][2]}].u64[0] = zc_rd64(c->mem, {p[1][3]}); c->xmm[{p[0][2]}].u64[1] = 0ULL;"
            if p[0][0] == "mem" and p[1][0] == "xmm":
                return f"zc_wr64(c->mem, {p[0][3]}, c->xmm[{p[1][2]}].u64[0]);"

        if mnem in ("movlpd", "movlps") and len(p) == 2:
            if p[0][0] == "xmm" and p[1][0] == "mem":
                return f"c->xmm[{p[0][2]}].u64[0] = zc_rd64(c->mem, {p[1][3]});"
            if p[0][0] == "mem" and p[1][0] == "xmm":
                return f"zc_wr64(c->mem, {p[0][3]}, c->xmm[{p[1][2]}].u64[0]);"

        if mnem in ("movhpd", "movhps") and len(p) == 2:
            if p[0][0] == "xmm" and p[1][0] == "mem":
                return f"c->xmm[{p[0][2]}].u64[1] = zc_rd64(c->mem, {p[1][3]});"
            if p[0][0] == "mem" and p[1][0] == "xmm":
                return f"zc_wr64(c->mem, {p[0][3]}, c->xmm[{p[1][2]}].u64[1]);"

        if mnem == "movlhps" and len(p) == 2 and p[0][0] == "xmm" and p[1][0] == "xmm":
            return f"c->xmm[{p[0][2]}].u64[1] = c->xmm[{p[1][2]}].u64[0];"

        def xmm_src(op):
            if op[0] == "xmm":
                return f"c->xmm[{op[2]}]"
            return None

        if mnem in ("ucomisd", "comisd") and len(p) == 2 and p[0][0] == "xmm":
            rhs = f"c->xmm[{p[1][2]}].f64[0]" if p[1][0] == "xmm" else f"zc_rdf64(c->mem, {p[1][3]})"
            return f"zc_sse_ucomisd(c, c->xmm[{p[0][2]}].f64[0], {rhs});"

        if mnem in ("ucomiss", "comiss") and len(p) == 2 and p[0][0] == "xmm":
            rhs = f"c->xmm[{p[1][2]}].f32[0]" if p[1][0] == "xmm" else f"zc_rdf32(c->mem, {p[1][3]})"
            return f"zc_sse_ucomiss(c, c->xmm[{p[0][2]}].f32[0], {rhs});"

        if mnem == "cvttss2si" and len(p) == 2 and p[0][0] == "reg":
            rhs = f"c->xmm[{p[1][2]}].f32[0]" if p[1][0] == "xmm" else f"zc_rdf32(c->mem, {p[1][3]})"
            return reg_write_expr(p[0][2], f"(int32_t)({rhs})")

        if mnem in ("cvttsd2si", "cvtsd2si") and len(p) == 2 and p[0][0] == "reg":
            rhs = f"c->xmm[{p[1][2]}].f64[0]" if p[1][0] == "xmm" else f"zc_rdf64(c->mem, {p[1][3]})"
            fn = "trunc" if mnem == "cvttsd2si" else "rint"
            return reg_write_expr(p[0][2], f"(int32_t){fn}({rhs})")

        if mnem in ("addsd", "subsd", "mulsd", "divsd") and len(p) == 2 and p[0][0] == "xmm":
            op_ch = {"addsd": "+", "subsd": "-", "mulsd": "*", "divsd": "/"}[mnem]
            rhs = f"c->xmm[{p[1][2]}].f64[0]" if p[1][0] == "xmm" else f"zc_rdf64(c->mem, {p[1][3]})"
            return f"c->xmm[{p[0][2]}].f64[0] {op_ch}= {rhs};"

        if mnem in ("addss", "subss", "mulss", "divss") and len(p) == 2 and p[0][0] == "xmm":
            op_ch = {"addss": "+", "subss": "-", "mulss": "*", "divss": "/"}[mnem]
            rhs = f"c->xmm[{p[1][2]}].f32[0]" if p[1][0] == "xmm" else f"zc_rdf32(c->mem, {p[1][3]})"
            return f"c->xmm[{p[0][2]}].f32[0] {op_ch}= {rhs};"

        if mnem in ("xorpd", "xorps", "pxor", "por", "orpd", "orps", "pand", "andpd", "andps", "pandn") and len(p) == 2 and p[0][0] == "xmm":
            d = p[0][2]
            if mnem in ("pxor", "xorpd", "xorps") and p[1][0] == "xmm" and p[1][2] == d:
                return f"c->xmm[{d}].u64[0] = 0ULL; c->xmm[{d}].u64[1] = 0ULL;"
            rhs_decl = (
                f"ZcXmmReg _s = c->xmm[{p[1][2]}];" if p[1][0] == "xmm"
                else f"ZcXmmReg _s; memcpy(&_s, c->mem + ({p[1][3]}), 16);"
            )
            if mnem in ("pxor", "xorpd", "xorps"):
                op_b = f"c->xmm[{d}].u64[0] ^= _s.u64[0]; c->xmm[{d}].u64[1] ^= _s.u64[1];"
            elif mnem in ("por", "orpd", "orps"):
                op_b = f"c->xmm[{d}].u64[0] |= _s.u64[0]; c->xmm[{d}].u64[1] |= _s.u64[1];"
            elif mnem in ("pand", "andpd", "andps"):
                op_b = f"c->xmm[{d}].u64[0] &= _s.u64[0]; c->xmm[{d}].u64[1] &= _s.u64[1];"
            else:
                op_b = f"c->xmm[{d}].u64[0] = (~c->xmm[{d}].u64[0]) & _s.u64[0]; c->xmm[{d}].u64[1] = (~c->xmm[{d}].u64[1]) & _s.u64[1];"
            return f"{{ {rhs_decl} {op_b} }}"

        if mnem in ("paddb", "paddw", "paddd", "paddq", "psubb", "psubw", "psubd", "psubq",
                    "paddsb", "paddsw", "paddusb", "paddusw", "psubsb", "psubsw", "psubusb", "psubusw",
                    "pmullw", "pmulhw", "pmulhuw", "pmulld", "pavgb", "pmaxub", "pmaxsw",
                    "pcmpeqb", "pcmpeqw", "pcmpeqd", "pcmpgtb", "pcmpgtw", "pcmpgtd") and len(p) == 2 and p[0][0] == "xmm":
            d = p[0][2]
            rhs_decl = f"ZcXmmReg _s = c->xmm[{p[1][2]}];" if p[1][0] == "xmm" else f"ZcXmmReg _s; memcpy(&_s, c->mem + ({p[1][3]}), 16);"
            return f"{{ {rhs_decl} zc_sse_{mnem}(&c->xmm[{d}], &_s); }}"

        if mnem in ("punpcklbw", "punpcklwd", "punpckldq", "punpcklqdq",
                    "punpckhbw", "punpckhwd", "punpckhdq", "punpckhqdq",
                    "packuswb", "packsswb", "packssdw", "pmaddwd", "pmuludq",
                    "psadbw", "pshufb", "unpcklps", "unpckhps", "unpcklpd") and len(p) == 2 and p[0][0] == "xmm":
            d = p[0][2]
            rhs_decl = f"ZcXmmReg _s = c->xmm[{p[1][2]}];" if p[1][0] == "xmm" else f"ZcXmmReg _s; memcpy(&_s, c->mem + ({p[1][3]}), 16);"
            return f"{{ {rhs_decl} zc_sse_{mnem}(&c->xmm[{d}], &_s); }}"

        if mnem in ("psllw", "pslld", "psllq", "psrlw", "psrld", "psrlq", "psraw", "psrad", "pslldq", "psrldq") and len(p) == 2 and p[0][0] == "xmm":
            d = p[0][2]
            cnt = f"0x{p[1][2]:x}u" if p[1][0] == "imm" else (f"c->xmm[{p[1][2]}].u64[0]" if p[1][0] == "xmm" else f"zc_rd64(c->mem, {p[1][3]})")
            return f"zc_sse_{mnem}(&c->xmm[{d}], (uint64_t)({cnt}));"

        if mnem in ("pshufd", "pshuflw", "pshufhw", "shufps") and len(p) == 3 and p[0][0] == "xmm" and p[2][0] == "imm":
            d = p[0][2]
            rhs_decl = f"ZcXmmReg _s = c->xmm[{p[1][2]}];" if p[1][0] == "xmm" else f"ZcXmmReg _s; memcpy(&_s, c->mem + ({p[1][3]}), 16);"
            return f"{{ {rhs_decl} zc_sse_{mnem}(&c->xmm[{d}], &_s, 0x{p[2][2]:x}u); }}"

        if mnem == "pmovmskb" and len(p) == 2 and p[0][0] == "reg" and p[1][0] == "xmm":
            return reg_write_expr(p[0][2], f"zc_sse_pmovmskb(&c->xmm[{p[1][2]}])")

        if mnem == "pextrw" and len(p) == 3 and p[0][0] == "reg" and p[1][0] == "xmm" and p[2][0] == "imm":
            return reg_write_expr(p[0][2], f"c->xmm[{p[1][2]}].u16[{p[2][2] & 7}]")

        if mnem == "pinsrw" and len(p) == 3 and p[0][0] == "xmm" and p[2][0] == "imm":
            v = read_op_c(p[1], 16)
            return f"c->xmm[{p[0][2]}].u16[{p[2][2] & 7}] = (uint16_t)({v});"

        if mnem in ("addps", "subps", "mulps", "addpd", "mulpd", "divpd") and len(p) == 2 and p[0][0] == "xmm":
            d = p[0][2]
            rhs_decl = f"ZcXmmReg _s = c->xmm[{p[1][2]}];" if p[1][0] == "xmm" else f"ZcXmmReg _s; memcpy(&_s, c->mem + ({p[1][3]}), 16);"
            op_ch = mnem[0]
            op_sym = {"a": "+", "s": "-", "m": "*", "d": "/"}[op_ch]
            if mnem.endswith("ps"):
                return f"{{ {rhs_decl} for (int _k=0;_k<4;_k++) c->xmm[{d}].f32[_k] {op_sym}= _s.f32[_k]; }}"
            return f"{{ {rhs_decl} for (int _k=0;_k<2;_k++) c->xmm[{d}].f64[_k] {op_sym}= _s.f64[_k]; }}"

    except Exception:
        pass

    # Clean, safe runtime fallback to zc_x86_exec_one for any rare / unhandled instruction
    return f"c->eip = 0x{va:x}u; return;"


def emit_common_header():
    return """#ifndef ZC_AOT_COMMON_H
#define ZC_AOT_COMMON_H

#include "zc_native_cpu.h"
#include "zc_x86_ops.h"
#include <math.h>
#include <string.h>

static inline int zc_sat_i8(int32_t v) { return v < -128 ? -128 : (v > 127 ? 127 : v); }
static inline int zc_sat_u8(int32_t v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }
static inline int zc_sat_i16(int32_t v) { return v < -32768 ? -32768 : (v > 32767 ? 32767 : v); }
static inline int zc_sat_u16(int32_t v) { return v < 0 ? 0 : (v > 65535 ? 65535 : v); }

static inline double zc_fpu_rd80(const uint8_t *mem, uint32_t va) {
    uint64_t mant = zc_rd64(mem, va);
    uint16_t se = zc_rd16(mem, va + 8);
    int sign = (se >> 15) & 1;
    int exp = (int)(se & 0x7FFFu);
    if (exp == 0 && mant == 0) return sign ? -0.0 : 0.0;
    if (exp == 0x7FFFu) return sign ? -INFINITY : INFINITY;
    double d = ldexp((double)mant, exp - 16383 - 63);
    return sign ? -d : d;
}

static inline void zc_fpu_wr80(uint8_t *mem, uint32_t va, double v) {
    if (v == 0.0) {
        zc_wr64(mem, va, 0ULL);
        zc_wr16(mem, va + 8, signbit(v) ? 0x8000u : 0u);
        return;
    }
    int sign = v < 0.0;
    double av = sign ? -v : v;
    int exp = 0;
    double frac = frexp(av, &exp); /* [0.5, 1.0) */
    uint64_t mant = (uint64_t)(frac * 18446744073709551616.0);
    if (mant == 0) mant = 0x8000000000000000ULL;
    uint16_t se = (uint16_t)((sign ? 0x8000u : 0u) | ((exp - 1 + 16383) & 0x7FFFu));
    zc_wr64(mem, va, mant);
    zc_wr16(mem, va + 8, se);
}

#define ZC_SSE_BIN8(NAME, EXPR) static inline void zc_sse_##NAME(ZcXmmReg *d, const ZcXmmReg *s) { for (int i=0;i<16;i++) { EXPR; } }
#define ZC_SSE_BIN16(NAME, EXPR) static inline void zc_sse_##NAME(ZcXmmReg *d, const ZcXmmReg *s) { for (int i=0;i<8;i++) { EXPR; } }
#define ZC_SSE_BIN32(NAME, EXPR) static inline void zc_sse_##NAME(ZcXmmReg *d, const ZcXmmReg *s) { for (int i=0;i<4;i++) { EXPR; } }
#define ZC_SSE_BIN64(NAME, EXPR) static inline void zc_sse_##NAME(ZcXmmReg *d, const ZcXmmReg *s) { for (int i=0;i<2;i++) { EXPR; } }

ZC_SSE_BIN8(paddb, d->u8[i] = (uint8_t)(d->u8[i] + s->u8[i]))
ZC_SSE_BIN16(paddw, d->u16[i] = (uint16_t)(d->u16[i] + s->u16[i]))
ZC_SSE_BIN32(paddd, d->u32[i] = d->u32[i] + s->u32[i])
ZC_SSE_BIN64(paddq, d->u64[i] = d->u64[i] + s->u64[i])
ZC_SSE_BIN8(psubb, d->u8[i] = (uint8_t)(d->u8[i] - s->u8[i]))
ZC_SSE_BIN16(psubw, d->u16[i] = (uint16_t)(d->u16[i] - s->u16[i]))
ZC_SSE_BIN32(psubd, d->u32[i] = d->u32[i] - s->u32[i])
ZC_SSE_BIN64(psubq, d->u64[i] = d->u64[i] - s->u64[i])
ZC_SSE_BIN8(paddsb, d->i8[i] = (int8_t)zc_sat_i8((int32_t)d->i8[i] + s->i8[i]))
ZC_SSE_BIN16(paddsw, d->i16[i] = (int16_t)zc_sat_i16((int32_t)d->i16[i] + s->i16[i]))
ZC_SSE_BIN8(paddusb, d->u8[i] = (uint8_t)zc_sat_u8((int32_t)d->u8[i] + s->u8[i]))
ZC_SSE_BIN16(paddusw, d->u16[i] = (uint16_t)zc_sat_u16((int32_t)d->u16[i] + s->u16[i]))
ZC_SSE_BIN8(psubsb, d->i8[i] = (int8_t)zc_sat_i8((int32_t)d->i8[i] - s->i8[i]))
ZC_SSE_BIN16(psubsw, d->i16[i] = (int16_t)zc_sat_i16((int32_t)d->i16[i] - s->i16[i]))
ZC_SSE_BIN8(psubusb, d->u8[i] = (uint8_t)zc_sat_u8((int32_t)d->u8[i] - s->u8[i]))
ZC_SSE_BIN16(psubusw, d->u16[i] = (uint16_t)zc_sat_u16((int32_t)d->u16[i] - s->u16[i]))
ZC_SSE_BIN16(pmullw, d->i16[i] = (int16_t)(d->i16[i] * s->i16[i]))
ZC_SSE_BIN16(pmulhw, d->i16[i] = (int16_t)(((int32_t)d->i16[i] * s->i16[i]) >> 16))
ZC_SSE_BIN16(pmulhuw, d->u16[i] = (uint16_t)(((uint32_t)d->u16[i] * s->u16[i]) >> 16))
ZC_SSE_BIN32(pmulld, d->i32[i] = (int32_t)(d->i32[i] * s->i32[i]))
ZC_SSE_BIN8(pavgb, d->u8[i] = (uint8_t)(((uint32_t)d->u8[i] + s->u8[i] + 1u) >> 1))
ZC_SSE_BIN8(pmaxub, if (s->u8[i] > d->u8[i]) d->u8[i] = s->u8[i])
ZC_SSE_BIN16(pmaxsw, if (s->i16[i] > d->i16[i]) d->i16[i] = s->i16[i])
ZC_SSE_BIN8(pcmpeqb, d->u8[i] = (d->u8[i] == s->u8[i]) ? 0xFFu : 0u)
ZC_SSE_BIN16(pcmpeqw, d->u16[i] = (d->u16[i] == s->u16[i]) ? 0xFFFFu : 0u)
ZC_SSE_BIN32(pcmpeqd, d->u32[i] = (d->u32[i] == s->u32[i]) ? 0xFFFFFFFFu : 0u)
ZC_SSE_BIN8(pcmpgtb, d->u8[i] = (d->i8[i] > s->i8[i]) ? 0xFFu : 0u)
ZC_SSE_BIN16(pcmpgtw, d->u16[i] = (d->i16[i] > s->i16[i]) ? 0xFFFFu : 0u)
ZC_SSE_BIN32(pcmpgtd, d->u32[i] = (d->i32[i] > s->i32[i]) ? 0xFFFFFFFFu : 0u)

static inline void zc_sse_punpcklbw(ZcXmmReg *d, const ZcXmmReg *s) { ZcXmmReg r; for(int i=0;i<8;i++){ r.u8[2*i]=d->u8[i]; r.u8[2*i+1]=s->u8[i]; } *d=r; }
static inline void zc_sse_punpckhbw(ZcXmmReg *d, const ZcXmmReg *s) { ZcXmmReg r; for(int i=0;i<8;i++){ r.u8[2*i]=d->u8[8+i]; r.u8[2*i+1]=s->u8[8+i]; } *d=r; }
static inline void zc_sse_punpcklwd(ZcXmmReg *d, const ZcXmmReg *s) { ZcXmmReg r; for(int i=0;i<4;i++){ r.u16[2*i]=d->u16[i]; r.u16[2*i+1]=s->u16[i]; } *d=r; }
static inline void zc_sse_punpckhwd(ZcXmmReg *d, const ZcXmmReg *s) { ZcXmmReg r; for(int i=0;i<4;i++){ r.u16[2*i]=d->u16[4+i]; r.u16[2*i+1]=s->u16[4+i]; } *d=r; }
static inline void zc_sse_punpckldq(ZcXmmReg *d, const ZcXmmReg *s) { ZcXmmReg r; r.u32[0]=d->u32[0]; r.u32[1]=s->u32[0]; r.u32[2]=d->u32[1]; r.u32[3]=s->u32[1]; *d=r; }
static inline void zc_sse_punpckhdq(ZcXmmReg *d, const ZcXmmReg *s) { ZcXmmReg r; r.u32[0]=d->u32[2]; r.u32[1]=s->u32[2]; r.u32[2]=d->u32[3]; r.u32[3]=s->u32[3]; *d=r; }
static inline void zc_sse_punpcklqdq(ZcXmmReg *d, const ZcXmmReg *s) { d->u64[1] = s->u64[0]; }
static inline void zc_sse_punpckhqdq(ZcXmmReg *d, const ZcXmmReg *s) { d->u64[0] = d->u64[1]; d->u64[1] = s->u64[1]; }
static inline void zc_sse_packuswb(ZcXmmReg *d, const ZcXmmReg *s) { ZcXmmReg r; for(int i=0;i<8;i++){ r.u8[i]=(uint8_t)zc_sat_u8(d->i16[i]); r.u8[8+i]=(uint8_t)zc_sat_u8(s->i16[i]); } *d=r; }
static inline void zc_sse_packsswb(ZcXmmReg *d, const ZcXmmReg *s) { ZcXmmReg r; for(int i=0;i<8;i++){ r.i8[i]=(int8_t)zc_sat_i8(d->i16[i]); r.i8[8+i]=(int8_t)zc_sat_i8(s->i16[i]); } *d=r; }
static inline void zc_sse_packssdw(ZcXmmReg *d, const ZcXmmReg *s) { ZcXmmReg r; for(int i=0;i<4;i++){ r.i16[i]=(int16_t)zc_sat_i16(d->i32[i]); r.i16[4+i]=(int16_t)zc_sat_i16(s->i32[i]); } *d=r; }
static inline void zc_sse_pmaddwd(ZcXmmReg *d, const ZcXmmReg *s) { ZcXmmReg r; for(int i=0;i<4;i++){ r.i32[i] = (int32_t)d->i16[2*i]*s->i16[2*i] + (int32_t)d->i16[2*i+1]*s->i16[2*i+1]; } *d=r; }
static inline void zc_sse_pmuludq(ZcXmmReg *d, const ZcXmmReg *s) { d->u64[0] = (uint64_t)d->u32[0]*s->u32[0]; d->u64[1] = (uint64_t)d->u32[2]*s->u32[2]; }
static inline void zc_sse_psadbw(ZcXmmReg *d, const ZcXmmReg *s) { uint16_t a=0,b=0; for(int i=0;i<8;i++){ int x=(int)d->u8[i]-(int)s->u8[i]; a+=(uint16_t)(x<0?-x:x); int y=(int)d->u8[8+i]-(int)s->u8[8+i]; b+=(uint16_t)(y<0?-y:y); } memset(d,0,16); d->u16[0]=a; d->u16[4]=b; }
static inline void zc_sse_pshufb(ZcXmmReg *d, const ZcXmmReg *s) { ZcXmmReg r; for(int i=0;i<16;i++) r.u8[i] = (s->u8[i] & 0x80u) ? 0u : d->u8[s->u8[i] & 0xFu]; *d=r; }
static inline void zc_sse_unpcklps(ZcXmmReg *d, const ZcXmmReg *s) { zc_sse_punpckldq(d, s); }
static inline void zc_sse_unpckhps(ZcXmmReg *d, const ZcXmmReg *s) { zc_sse_punpckhdq(d, s); }
static inline void zc_sse_unpcklpd(ZcXmmReg *d, const ZcXmmReg *s) { zc_sse_punpcklqdq(d, s); }
static inline uint32_t zc_sse_pmovmskb(const ZcXmmReg *s) { uint32_t m=0; for(int i=0;i<16;i++) if(s->u8[i]&0x80u) m|=(1u<<i); return m; }
static inline void zc_sse_psllw(ZcXmmReg *d, uint64_t c) { if(c>=16){memset(d,0,16);return;} for(int i=0;i<8;i++) d->u16[i]<<=c; }
static inline void zc_sse_pslld(ZcXmmReg *d, uint64_t c) { if(c>=32){memset(d,0,16);return;} for(int i=0;i<4;i++) d->u32[i]<<=c; }
static inline void zc_sse_psllq(ZcXmmReg *d, uint64_t c) { if(c>=64){memset(d,0,16);return;} for(int i=0;i<2;i++) d->u64[i]<<=c; }
static inline void zc_sse_psrlw(ZcXmmReg *d, uint64_t c) { if(c>=16){memset(d,0,16);return;} for(int i=0;i<8;i++) d->u16[i]>>=c; }
static inline void zc_sse_psrld(ZcXmmReg *d, uint64_t c) { if(c>=32){memset(d,0,16);return;} for(int i=0;i<4;i++) d->u32[i]>>=c; }
static inline void zc_sse_psrlq(ZcXmmReg *d, uint64_t c) { if(c>=64){memset(d,0,16);return;} for(int i=0;i<2;i++) d->u64[i]>>=c; }
static inline void zc_sse_psraw(ZcXmmReg *d, uint64_t c) { uint64_t s=c>15?15:c; for(int i=0;i<8;i++) d->i16[i]=(int16_t)(d->i16[i]>>s); }
static inline void zc_sse_psrad(ZcXmmReg *d, uint64_t c) { uint64_t s=c>31?31:c; for(int i=0;i<4;i++) d->i32[i]=(int32_t)(d->i32[i]>>s); }
static inline void zc_sse_pslldq(ZcXmmReg *d, uint64_t c) { if(c>=16){memset(d,0,16);return;} ZcXmmReg r; memset(&r,0,16); for(int i=(int)c;i<16;i++) r.u8[i]=d->u8[i-(int)c]; *d=r; }
static inline void zc_sse_psrldq(ZcXmmReg *d, uint64_t c) { if(c>=16){memset(d,0,16);return;} ZcXmmReg r; memset(&r,0,16); for(int i=0;i<16-(int)c;i++) r.u8[i]=d->u8[i+(int)c]; *d=r; }
static inline void zc_sse_pshufd(ZcXmmReg *d, const ZcXmmReg *s, uint32_t imm) { ZcXmmReg r; for(int i=0;i<4;i++) r.u32[i]=s->u32[(imm>>(2*i))&3u]; *d=r; }
static inline void zc_sse_pshuflw(ZcXmmReg *d, const ZcXmmReg *s, uint32_t imm) { ZcXmmReg r=*s; for(int i=0;i<4;i++) r.u16[i]=s->u16[(imm>>(2*i))&3u]; *d=r; }
static inline void zc_sse_pshufhw(ZcXmmReg *d, const ZcXmmReg *s, uint32_t imm) { ZcXmmReg r=*s; for(int i=0;i<4;i++) r.u16[4+i]=s->u16[4+((imm>>(2*i))&3u)]; *d=r; }
static inline void zc_sse_shufps(ZcXmmReg *d, const ZcXmmReg *s, uint32_t imm) { ZcXmmReg r; r.u32[0]=d->u32[imm&3u]; r.u32[1]=d->u32[(imm>>2)&3u]; r.u32[2]=s->u32[(imm>>4)&3u]; r.u32[3]=s->u32[(imm>>6)&3u]; *d=r; }

#endif
"""


def generate_module(pe_path, out_dir, prefix, extra_seeds, num_chunks, decl_extra="", init_fn_name="zc_aot_init_zuma", emit_static_diff=False):
    os.makedirs(out_dir, exist_ok=True)
    pe = read_pe_info(pe_path)
    insns = disassemble_pe(pe_path)
    func_blocks, all_seeds = discover_functions_and_cfgs(pe, insns, extra_seeds)

    sorted_funcs = sorted(func_blocks.keys())
    chunks = [[] for _ in range(num_chunks)]
    for idx, fva in enumerate(sorted_funcs):
        chunks[idx % num_chunks].append(fva)

    # Write shared header + declarations header
    with open(os.path.join(out_dir, "zc_aot_common.h"), "w") as f:
        f.write(emit_common_header())

    with open(os.path.join(out_dir, f"{prefix}_decls.h"), "w") as f:
        f.write(f"#ifndef ZC_{prefix.upper()}_DECLS_H\n#define ZC_{prefix.upper()}_DECLS_H\n")
        f.write('#include "zc_native_cpu.h"\n')
        if decl_extra:
            f.write(decl_extra)
        for fva in sorted_funcs:
            f.write(f"void {prefix}_{fva:08x}(ZcCpu *c);\n")
        f.write("#endif\n")

    reg_pairs = []  # (va, fn_sym)
    claimed_vas = set(sorted_funcs)
    total_insns_lifted = 0

    for ci, fvas in enumerate(chunks):
        c_path = os.path.join(out_dir, f"{prefix}_aot_{ci:02d}.c")
        with open(c_path, "w") as f:
            f.write('#include "zc_aot_common.h"\n')
            f.write(f'#include "{prefix}_decls.h"\n\n')
            for fva in fvas:
                bbs, fn_insns, intra = func_blocks[fva]
                bbs = [fva] + [b for b in bbs if b != fva]
                fn_sym = f"{prefix}_{fva:08x}"
                f.write(f"void {fn_sym}(ZcCpu *c) {{\n")

                # Collect unique BB entries in this function for mid-function entry
                own_bbs = [bbs[0]]
                for bva in bbs[1:]:
                    if bva not in claimed_vas:
                        claimed_vas.add(bva)
                        own_bbs.append(bva)

                if len(own_bbs) > 1:
                    f.write(f"    if (__builtin_expect(c->eip != 0x{fva:x}u, 0)) {{\n")
                    f.write("        switch (c->eip) {\n")
                    for bva in own_bbs[1:]:
                        f.write(f"            case 0x{bva:x}u: goto L_{bva:08x};\n")
                    f.write("            default: return;\n")
                    f.write("        }\n")
                    f.write("    }\n")

                bb_set = set(bbs)
                for bidx, bva in enumerate(bbs):
                    cur = bva
                    blk_lines = []
                    blk_len = 0
                    blk_insns = 0
                    fallthrough_va = None
                    while True:
                        if cur not in fn_insns:
                            fallthrough_va = cur
                            break
                        if cur != bva and cur in bb_set:
                            fallthrough_va = cur
                            break
                        sz, raw, asm = fn_insns[cur]
                        blk_len += sz
                        blk_insns += 1
                        stmt = translate_insn(cur, sz, raw, asm, all_seeds, set(bbs) | intra, prefix)
                        if stmt is not None:
                            blk_lines.append(stmt)
                        total_insns_lifted += 1
                        mnem, _ = parse_asm(asm)
                        nxt = cur + sz
                        if mnem in ("jmp", "ret", "retf", "iretd", "int3", "ud2", "hlt", "<unknown>"):
                            fallthrough_va = None
                            break
                        if (mnem.startswith("j") and mnem[1:] in CC_MAP) or mnem in ("jecxz", "loop", "loope", "loopne"):
                            fallthrough_va = nxt
                            break
                        cur = nxt

                    f.write(f"L_{bva:08x}:;\n")
                    f.write(
                        f"    if (__builtin_expect(c->arena->dirty_page[0x{bva:x}u >> 12], 0) && "
                        f"zc_arena_is_range_patched(c->arena, 0x{bva:x}u, {max(1, blk_len)}u)) {{ "
                        f"c->eip = 0x{bva:x}u; return; }}\n"
                    )
                    f.write(f"    c->insns_executed += {max(1, blk_insns)}u;\n")
                    for stmt in blk_lines:
                        f.write(f"    {stmt}\n")
                    if fallthrough_va is not None:
                        next_bva = bbs[bidx + 1] if bidx + 1 < len(bbs) else None
                        if fallthrough_va in bb_set:
                            if next_bva != fallthrough_va:
                                f.write(f"    goto L_{fallthrough_va:08x};\n")
                        else:
                            f.write(f"    c->eip = 0x{fallthrough_va:x}u; return;\n")

                f.write("}\n\n")
                for bva in own_bbs:
                    reg_pairs.append((bva, fn_sym))

    # Write registration file (+ optional vanilla .text baseline diff marker)
    reg_path = os.path.join(out_dir, f"{prefix}_reg.c")
    with open(reg_path, "w") as f:
        f.write(f'#include "{prefix}_decls.h"\n\n')
        f.write("typedef struct { uint32_t va; ZcAotFn fn; } ZcAotRegEntry;\n")
        f.write(f"static const ZcAotRegEntry g_{prefix}_reg_table[] = {{\n")
        for va, sym in sorted(reg_pairs):
            f.write(f"    {{ 0x{va:08x}u, {sym} }},\n")
        f.write("};\n\n")
        f.write(f"void {init_fn_name}(void) {{\n")
        f.write(f"    size_t n = sizeof(g_{prefix}_reg_table) / sizeof(g_{prefix}_reg_table[0]);\n")
        f.write("    for (size_t i = 0; i < n; i++) {\n")
        f.write(f"        zc_aot_register(g_{prefix}_reg_table[i].va, g_{prefix}_reg_table[i].fn);\n")
        f.write("    }\n")
        f.write("}\n")

        if emit_static_diff:
            tsec = [s for s in pe["secs"] if s["name"] == ".text"][0]
            tva = tsec["va"]
            tbytes = pe["va_bytes"](tva, tsec["vsz"])
            f.write(f"\n#define ZC_VANILLA_TEXT_VA   0x{tva:08x}u\n")
            f.write(f"#define ZC_VANILLA_TEXT_SIZE {len(tbytes)}u\n")
            f.write("static const uint8_t g_vanilla_text[ZC_VANILLA_TEXT_SIZE] = {\n")
            for i in range(0, len(tbytes), 16):
                chunk = tbytes[i:i + 16]
                f.write("    " + ",".join(f"0x{b:02x}" for b in chunk) + ",\n")
            f.write("};\n\n")
            f.write(
                """void zc_zuma_mark_static_diffs(ZcMemArena *arena) {
    if (!arena || !arena->base) return;
    const uint8_t *cur = arena->base + ZC_VANILLA_TEXT_VA;
    uint32_t run_start = 0, in_run = 0;
    for (uint32_t i = 0; i < ZC_VANILLA_TEXT_SIZE; i++) {
        if (cur[i] != g_vanilla_text[i]) {
            if (!in_run) { run_start = i; in_run = 1; }
        } else if (in_run) {
            zc_arena_mark_patched(arena, ZC_VANILLA_TEXT_VA + run_start, i - run_start);
            in_run = 0;
        }
    }
    if (in_run) {
        zc_arena_mark_patched(arena, ZC_VANILLA_TEXT_VA + run_start, ZC_VANILLA_TEXT_SIZE - run_start);
    }
}
"""
            )

    return len(sorted_funcs), len(reg_pairs), total_insns_lifted, all_seeds


def main():
    game_dir = sys.argv[1]
    out_base = sys.argv[2]
    zuma_c = sys.argv[3]

    with open(zuma_c, "r", errors="replace") as f:
        ghidra_seeds = {int(m, 16) for m in re.findall(r"^// Function: \S+ @ ([0-9a-fA-F]+)", f.read(), re.M)}

    bak_exe = os.path.join(game_dir, "bak", "Zuma.exe")
    zuma_dir = os.path.join(out_base, "zuma")
    nf, nr, ni, _ = generate_module(
        bak_exe, zuma_dir, "zfn", ghidra_seeds, 24,
        init_fn_name="zc_aot_init_zuma", emit_static_diff=True
    )
    print(f"Zuma.exe AOT: {nf} funcs, {nr} registered entries, {ni} insns across 24 C files")

    mods_dir = os.path.join(out_base, "mods")
    os.makedirs(mods_dir, exist_ok=True)
    with open(os.path.join(mods_dir, "zc_aot_common.h"), "w") as f:
        f.write(emit_common_header())

    mod_inits = []
    dlls = sorted(
        os.path.join(game_dir, "modules", fn)
        for fn in os.listdir(os.path.join(game_dir, "modules"))
        if fn.lower().endswith(".dll")
    )
    for dll in dlls:
        stem = os.path.splitext(os.path.basename(dll))[0].lower()
        pfx = f"m_{stem}"
        sub = os.path.join(mods_dir, stem)
        init_fn = f"zc_aot_init_mod_{stem}"
        dnf, dnr, dni, _ = generate_module(
            dll, sub, pfx, set(), 2,
            init_fn_name=init_fn, emit_static_diff=False
        )
        mod_inits.append(init_fn)
        print(f"  {stem}.dll: {dnf} funcs, {dnr} entries, {dni} insns")

    with open(os.path.join(mods_dir, "mods_reg.c"), "w") as f:
        for fn in mod_inits:
            f.write(f"void {fn}(void);\n")
        f.write("\nvoid zc_aot_init_mods(void) {\n")
        for fn in mod_inits:
            f.write(f"    {fn}();\n")
        f.write("}\n")
    print(f"All {len(dlls)} sidecar DLLs lifted cleanly.")


if __name__ == "__main__":
    main()
