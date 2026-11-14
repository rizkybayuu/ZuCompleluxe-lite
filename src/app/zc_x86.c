#include "zc_x86.h"
#include <string.h>

static int32_t read_s8(const uint8_t *p) { return (int8_t)p[0]; }
static uint16_t read_u16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static int16_t read_s16(const uint8_t *p) { return (int16_t)read_u16(p); }
static uint32_t read_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static int32_t read_s32(const uint8_t *p) { return (int32_t)read_u32(p); }

static bool is_prefix_byte(uint8_t b) {
    return b == 0xF0 || b == 0xF2 || b == 0xF3 ||
           b == 0x2E || b == 0x36 || b == 0x3E || b == 0x26 ||
           b == 0x64 || b == 0x65 || b == 0x66 || b == 0x67;
}

/* Decode ModR/M + optional SIB + displacement in 32-bit addressing mode.
 * Returns number of bytes consumed from buf[pos..avail-1], or -1 on bounds error. */
static int decode_modrm(const uint8_t *buf, size_t avail, size_t pos, bool addr16,
                        zc_x86_op_t *out_rm, uint8_t *out_reg_field) {
    if (pos >= avail) return -1;
    uint8_t modrm = buf[pos++];
    uint8_t mod = (modrm >> 6) & 3;
    uint8_t reg = (modrm >> 3) & 7;
    uint8_t rm  = modrm & 7;
    if (out_reg_field) *out_reg_field = reg;

    memset(out_rm, 0, sizeof(*out_rm));
    out_rm->base = ZC_REG_NONE;
    out_rm->index = ZC_REG_NONE;
    out_rm->reg = ZC_REG_NONE;

    if (mod == 3) {
        out_rm->type = ZC_OP_REG;
        out_rm->reg = (zc_x86_reg_t)rm;
        return 1;
    }

    out_rm->type = ZC_OP_MEM;
    out_rm->scale = 1;
    size_t start_pos = pos - 1;

    if (addr16) {
        if (mod == 0 && rm == 6) {
            if (pos + 2 > avail) return -1;
            out_rm->disp = read_s16(buf + pos);
            pos += 2;
        } else if (mod == 1) {
            if (pos + 1 > avail) return -1;
            out_rm->disp = read_s8(buf + pos);
            pos += 1;
        } else if (mod == 2) {
            if (pos + 2 > avail) return -1;
            out_rm->disp = read_s16(buf + pos);
            pos += 2;
        }
        return (int)(pos - start_pos);
    }

    if (rm == 4) {
        if (pos >= avail) return -1;
        uint8_t sib = buf[pos++];
        uint8_t scale = 1u << ((sib >> 6) & 3);
        uint8_t idx   = (sib >> 3) & 7;
        uint8_t base  = sib & 7;

        out_rm->scale = scale;
        out_rm->index = (idx == 4) ? ZC_REG_NONE : (zc_x86_reg_t)idx;
        if (mod == 0 && base == 5) {
            out_rm->base = ZC_REG_NONE;
            if (pos + 4 > avail) return -1;
            out_rm->disp = read_s32(buf + pos);
            pos += 4;
        } else {
            out_rm->base = (zc_x86_reg_t)base;
        }
    } else if (mod == 0 && rm == 5) {
        out_rm->base = ZC_REG_NONE;
        if (pos + 4 > avail) return -1;
        out_rm->disp = read_s32(buf + pos);
        pos += 4;
    } else {
        out_rm->base = (zc_x86_reg_t)rm;
    }

    if (mod == 1) {
        if (pos + 1 > avail) return -1;
        out_rm->disp = read_s8(buf + pos);
        pos += 1;
    } else if (mod == 2) {
        if (pos + 4 > avail) return -1;
        out_rm->disp = read_s32(buf + pos);
        pos += 4;
    }

    return (int)(pos - start_pos);
}

static zc_x86_mnemonic_t alu_group_mnem(uint8_t idx) {
    switch (idx & 7) {
        case 0: return ZC_INSN_ADD;
        case 4: return ZC_INSN_ADD; /* reuse AND? no, keep separate unless needed */
        case 5: return ZC_INSN_SUB;
        case 6: return ZC_INSN_XOR;
        case 7: return ZC_INSN_CMP;
        default: return ZC_INSN_OTHER;
    }
}

static zc_x86_op_t make_reg_op(uint8_t r) {
    zc_x86_op_t op;
    memset(&op, 0, sizeof(op));
    op.type = ZC_OP_REG;
    op.reg = (zc_x86_reg_t)(r & 7);
    op.base = ZC_REG_NONE;
    op.index = ZC_REG_NONE;
    return op;
}

static zc_x86_op_t make_imm_op(uint32_t imm) {
    zc_x86_op_t op;
    memset(&op, 0, sizeof(op));
    op.type = ZC_OP_IMM;
    op.reg = ZC_REG_NONE;
    op.base = ZC_REG_NONE;
    op.index = ZC_REG_NONE;
    op.imm = imm;
    return op;
}

static zc_x86_op_t make_abs_mem_op(uint32_t addr) {
    zc_x86_op_t op;
    memset(&op, 0, sizeof(op));
    op.type = ZC_OP_MEM;
    op.reg = ZC_REG_NONE;
    op.base = ZC_REG_NONE;
    op.index = ZC_REG_NONE;
    op.scale = 1;
    op.disp = (int32_t)addr;
    return op;
}

int zc_x86_decode(const uint8_t *code, size_t avail, uint32_t va, zc_x86_insn_t *out) {
    if (!code || avail == 0 || !out) return 0;
    memset(out, 0, sizeof(*out));
    out->address = va;
    out->ops[0].reg = out->ops[0].base = out->ops[0].index = ZC_REG_NONE;
    out->ops[1].reg = out->ops[1].base = out->ops[1].index = ZC_REG_NONE;

    size_t pos = 0;
    bool pfx66 = false;
    bool pfx67 = false;
    while (pos < avail && pos < 4 && is_prefix_byte(code[pos])) {
        if (code[pos] == 0x66) pfx66 = true;
        if (code[pos] == 0x67) pfx67 = true;
        pos++;
    }
    if (pos >= avail) return 0;

    uint8_t imm_sz = pfx66 ? 2 : 4;
    out->op_size = imm_sz;
    uint8_t op = code[pos++];

    if (op == 0x0F) {
        if (pos >= avail) return 0;
        uint8_t op2 = code[pos++];
        if (op2 >= 0x80 && op2 <= 0x8F) {
            if (pos + imm_sz > avail) return 0;
            int32_t rel = pfx66 ? read_s16(code + pos) : read_s32(code + pos);
            pos += imm_sz;
            out->mnemonic = ZC_INSN_JCC;
            out->jcc_cc = (uint8_t)(op2 & 0x0F);
            out->op_count = 1;
            out->imm_va = va + (uint32_t)pos + (uint32_t)rel;
            out->has_imm_va = true;
            out->ops[0] = make_imm_op(out->imm_va);
        } else if (op2 == 0xAF || op2 == 0xBA || op2 == 0xB6 || op2 == 0xB7 ||
                   op2 == 0xBE || op2 == 0xBF || (op2 >= 0x40 && op2 <= 0x4F) ||
                   (op2 >= 0x90 && op2 <= 0x9F) || op2 == 0xA3 || op2 == 0xAB ||
                   op2 == 0xB3 || op2 == 0xBB || op2 == 0xBC || op2 == 0xBD) {
            zc_x86_op_t rm;
            uint8_t reg = 0;
            int mlen = decode_modrm(code, avail, pos, pfx67, &rm, &reg);
            if (mlen < 0) return 0;
            pos += (size_t)mlen;
            if (op2 == 0xBA) {
                if (pos + 1 > avail) return 0;
                pos += 1;
            }
            if (op2 == 0xAF) out->mnemonic = ZC_INSN_IMUL;
            else if (op2 == 0xB6 || op2 == 0xB7 || op2 == 0xBE || op2 == 0xBF) out->mnemonic = ZC_INSN_MOV;
            else out->mnemonic = ZC_INSN_OTHER;
            out->op_count = 2;
            out->ops[0] = make_reg_op(reg);
            out->ops[1] = rm;
        } else if (op2 == 0x1F || op2 == 0x0D) {
            zc_x86_op_t rm;
            uint8_t reg = 0;
            int mlen = decode_modrm(code, avail, pos, pfx67, &rm, &reg);
            if (mlen < 0) return 0;
            pos += (size_t)mlen;
            out->mnemonic = ZC_INSN_NOP;
        } else if (op2 == 0xA4 || op2 == 0xAC) {
            zc_x86_op_t rm;
            uint8_t reg = 0;
            int mlen = decode_modrm(code, avail, pos, pfx67, &rm, &reg);
            if (mlen < 0 || pos + (size_t)mlen + 1 > avail) return 0;
            pos += (size_t)mlen + 1;
            out->mnemonic = ZC_INSN_OTHER;
        } else if (op2 == 0xA5 || op2 == 0xAD || op2 == 0xB0 || op2 == 0xB1 ||
                   op2 == 0xC0 || op2 == 0xC1 || op2 == 0x2F || op2 == 0x2E ||
                   op2 == 0x10 || op2 == 0x11) {
            zc_x86_op_t rm;
            uint8_t reg = 0;
            int mlen = decode_modrm(code, avail, pos, pfx67, &rm, &reg);
            if (mlen < 0) return 0;
            pos += (size_t)mlen;
            out->mnemonic = ZC_INSN_OTHER;
        } else if (op2 >= 0xC8 && op2 <= 0xCF) {
            out->mnemonic = ZC_INSN_OTHER;
        } else {
            return 0;
        }
    } else if (op <= 0x3F) {
        uint8_t row = op & 0x07;
        uint8_t grp = (op >> 3) & 7;
        if (row <= 3) {
            zc_x86_op_t rm;
            uint8_t reg = 0;
            int mlen = decode_modrm(code, avail, pos, pfx67, &rm, &reg);
            if (mlen < 0) return 0;
            pos += (size_t)mlen;
            out->mnemonic = alu_group_mnem(grp);
            if (grp == 1 || grp == 2 || grp == 3 || grp == 4) out->mnemonic = ZC_INSN_OTHER;
            out->op_size = (row == 0 || row == 2) ? 1 : imm_sz;
            out->op_count = 2;
            if (row <= 1) { out->ops[0] = rm; out->ops[1] = make_reg_op(reg); }
            else          { out->ops[0] = make_reg_op(reg); out->ops[1] = rm; }
        } else if (row == 4) {
            if (pos + 1 > avail) return 0;
            uint8_t imm8 = code[pos++];
            out->mnemonic = alu_group_mnem(grp);
            if (grp >= 1 && grp <= 4) out->mnemonic = ZC_INSN_OTHER;
            out->op_size = 1;
            out->op_count = 2;
            out->ops[0] = make_reg_op(0);
            out->ops[1] = make_imm_op(imm8);
        } else if (row == 5) {
            if (pos + imm_sz > avail) return 0;
            uint32_t imm = pfx66 ? read_u16(code + pos) : read_u32(code + pos);
            pos += imm_sz;
            out->mnemonic = alu_group_mnem(grp);
            if (grp >= 1 && grp <= 4) out->mnemonic = ZC_INSN_OTHER;
            out->op_count = 2;
            out->ops[0] = make_reg_op(0);
            out->ops[1] = make_imm_op(imm);
        } else {
            out->mnemonic = ZC_INSN_OTHER; /* push/pop seg / daa etc. */
        }
    } else if (op >= 0x40 && op <= 0x4F) {
        out->mnemonic = (op < 0x48) ? ZC_INSN_INC : ZC_INSN_DEC;
        out->op_count = 1;
        out->ops[0] = make_reg_op((uint8_t)(op & 7));
    } else if (op >= 0x50 && op <= 0x5F) {
        out->mnemonic = (op < 0x58) ? ZC_INSN_PUSH : ZC_INSN_POP;
        out->op_count = 1;
        out->ops[0] = make_reg_op((uint8_t)(op & 7));
    } else if (op == 0x60 || op == 0x61 || op == 0x98 || op == 0x99 || op == 0x9C || op == 0x9D ||
               op == 0x9E || op == 0xC9 || op == 0xC3 || op == 0xCB || op == 0xCC || op == 0xF4 ||
               op == 0xFC || op == 0xFD || op == 0xA4 || op == 0xA5 || op == 0xA6 || op == 0xA7 ||
               op == 0xAA || op == 0xAB || op == 0xAC || op == 0xAD || op == 0xAE || op == 0xAF ||
               op == 0x90) {
        if (op == 0x90) out->mnemonic = ZC_INSN_NOP;
        else if (op == 0xC3 || op == 0xCB) out->mnemonic = ZC_INSN_RET;
        else out->mnemonic = ZC_INSN_OTHER;
    } else if (op == 0x68 || op == 0x6A) {
        size_t sz = (op == 0x6A) ? 1 : imm_sz;
        if (pos + sz > avail) return 0;
        uint32_t imm = (op == 0x6A) ? (uint32_t)read_s8(code + pos) : (pfx66 ? read_u16(code + pos) : read_u32(code + pos));
        pos += sz;
        out->mnemonic = ZC_INSN_PUSH;
        out->op_count = 1;
        out->ops[0] = make_imm_op(imm);
    } else if (op == 0x69 || op == 0x6B) {
        zc_x86_op_t rm;
        uint8_t reg = 0;
        int mlen = decode_modrm(code, avail, pos, pfx67, &rm, &reg);
        if (mlen < 0) return 0;
        pos += (size_t)mlen;
        size_t isz = (op == 0x6B) ? 1 : imm_sz;
        if (pos + isz > avail) return 0;
        uint32_t imm = (op == 0x6B) ? (uint32_t)read_s8(code + pos) : (pfx66 ? read_u16(code + pos) : read_u32(code + pos));
        pos += isz;
        out->mnemonic = ZC_INSN_IMUL;
        out->op_count = 2;
        out->ops[0] = make_reg_op(reg);
        out->ops[1] = make_imm_op(imm); /* Keep factor accessible */
    } else if (op >= 0x70 && op <= 0x7F) {
        if (pos + 1 > avail) return 0;
        int32_t rel = read_s8(code + pos);
        pos += 1;
        out->mnemonic = ZC_INSN_JCC;
        out->jcc_cc = (uint8_t)(op & 0x0F);
        out->op_count = 1;
        out->imm_va = va + (uint32_t)pos + (uint32_t)rel;
        out->has_imm_va = true;
        out->ops[0] = make_imm_op(out->imm_va);
    } else if (op >= 0x80 && op <= 0x83) {
        zc_x86_op_t rm;
        uint8_t grp = 0;
        int mlen = decode_modrm(code, avail, pos, pfx67, &rm, &grp);
        if (mlen < 0) return 0;
        pos += (size_t)mlen;
        size_t isz = (op == 0x81) ? imm_sz : 1;
        if (pos + isz > avail) return 0;
        uint32_t imm = (op == 0x83) ? (uint32_t)read_s8(code + pos)
                     : (op == 0x81 ? (pfx66 ? read_u16(code + pos) : read_u32(code + pos)) : code[pos]);
        pos += isz;
        out->op_size = (op == 0x80 || op == 0x82) ? 1 : imm_sz;
        out->mnemonic = alu_group_mnem(grp);
        if (grp >= 1 && grp <= 4) out->mnemonic = ZC_INSN_OTHER;
        out->op_count = 2;
        out->ops[0] = rm;
        out->ops[1] = make_imm_op(imm);
    } else if (op == 0x84 || op == 0x85 || (op >= 0x88 && op <= 0x8B) || op == 0x8D) {
        zc_x86_op_t rm;
        uint8_t reg = 0;
        int mlen = decode_modrm(code, avail, pos, pfx67, &rm, &reg);
        if (mlen < 0) return 0;
        pos += (size_t)mlen;
        out->op_size = (op == 0x84 || op == 0x88 || op == 0x8A) ? 1 : imm_sz;
        if (op == 0x84 || op == 0x85) {
            out->mnemonic = ZC_INSN_TEST;
            out->op_count = 2;
            out->ops[0] = rm;
            out->ops[1] = make_reg_op(reg);
        } else if (op == 0x8D) {
            out->mnemonic = ZC_INSN_LEA;
            out->op_count = 2;
            out->ops[0] = make_reg_op(reg);
            out->ops[1] = rm;
        } else {
            out->mnemonic = ZC_INSN_MOV;
            out->op_count = 2;
            if (op == 0x88 || op == 0x89) { out->ops[0] = rm; out->ops[1] = make_reg_op(reg); }
            else                           { out->ops[0] = make_reg_op(reg); out->ops[1] = rm; }
        }
    } else if (op == 0x8F) {
        zc_x86_op_t rm;
        uint8_t reg = 0;
        int mlen = decode_modrm(code, avail, pos, pfx67, &rm, &reg);
        if (mlen < 0) return 0;
        pos += (size_t)mlen;
        out->mnemonic = ZC_INSN_POP;
        out->op_count = 1;
        out->ops[0] = rm;
    } else if (op >= 0xA0 && op <= 0xA3) {
        size_t asz = pfx67 ? 2 : 4;
        if (pos + asz > avail) return 0;
        uint32_t addr = pfx67 ? read_u16(code + pos) : read_u32(code + pos);
        pos += asz;
        out->mnemonic = ZC_INSN_MOV;
        out->op_size = (op == 0xA0 || op == 0xA2) ? 1 : imm_sz;
        out->op_count = 2;
        if (op <= 0xA1) { out->ops[0] = make_reg_op(0); out->ops[1] = make_abs_mem_op(addr); }
        else            { out->ops[0] = make_abs_mem_op(addr); out->ops[1] = make_reg_op(0); }
    } else if (op == 0xA8 || op == 0xA9) {
        size_t isz = (op == 0xA8) ? 1 : imm_sz;
        if (pos + isz > avail) return 0;
        uint32_t imm = (op == 0xA8) ? code[pos] : (pfx66 ? read_u16(code + pos) : read_u32(code + pos));
        pos += isz;
        out->mnemonic = ZC_INSN_TEST;
        out->op_size = (uint8_t)isz;
        out->op_count = 2;
        out->ops[0] = make_reg_op(0);
        out->ops[1] = make_imm_op(imm);
    } else if (op >= 0xB0 && op <= 0xBF) {
        size_t isz = (op < 0xB8) ? 1 : imm_sz;
        if (pos + isz > avail) return 0;
        uint32_t imm = (isz == 1) ? code[pos] : (isz == 2 ? read_u16(code + pos) : read_u32(code + pos));
        pos += isz;
        out->mnemonic = ZC_INSN_MOV;
        out->op_size = (uint8_t)isz;
        out->op_count = 2;
        out->ops[0] = make_reg_op((uint8_t)(op & 7));
        out->ops[1] = make_imm_op(imm);
    } else if (op == 0xC0 || op == 0xC1 || op == 0xC6 || op == 0xC7) {
        zc_x86_op_t rm;
        uint8_t reg = 0;
        int mlen = decode_modrm(code, avail, pos, pfx67, &rm, &reg);
        if (mlen < 0) return 0;
        pos += (size_t)mlen;
        size_t isz = (op == 0xC0 || op == 0xC1 || op == 0xC6) ? 1 : imm_sz;
        if (pos + isz > avail) return 0;
        uint32_t imm = (isz == 1) ? code[pos] : (isz == 2 ? read_u16(code + pos) : read_u32(code + pos));
        pos += isz;
        out->mnemonic = (op == 0xC6 || op == 0xC7) ? ZC_INSN_MOV : ZC_INSN_OTHER;
        out->op_size = (op == 0xC6) ? 1 : imm_sz;
        out->op_count = 2;
        out->ops[0] = rm;
        out->ops[1] = make_imm_op(imm);
    } else if (op == 0xC2 || op == 0xCA) {
        if (pos + 2 > avail) return 0;
        uint16_t imm = read_u16(code + pos);
        pos += 2;
        out->mnemonic = ZC_INSN_RET;
        out->op_count = 1;
        out->ops[0] = make_imm_op(imm);
    } else if (op == 0xCD) {
        if (pos + 1 > avail) return 0;
        pos += 1;
        out->mnemonic = ZC_INSN_OTHER;
    } else if (op == 0xD0 || op == 0xD1 || op == 0xD2 || op == 0xD3) {
        zc_x86_op_t rm;
        uint8_t reg = 0;
        int mlen = decode_modrm(code, avail, pos, pfx67, &rm, &reg);
        if (mlen < 0) return 0;
        pos += (size_t)mlen;
        out->mnemonic = ZC_INSN_OTHER;
    } else if (op >= 0xD8 && op <= 0xDF) {
        zc_x86_op_t rm;
        uint8_t reg = 0;
        int mlen = decode_modrm(code, avail, pos, pfx67, &rm, &reg);
        if (mlen < 0) return 0;
        pos += (size_t)mlen;
        out->mnemonic = (op == 0xD8 && reg == 3) ? ZC_INSN_FCOMP : ZC_INSN_OTHER;
        out->op_count = 1;
        out->ops[0] = rm;
    } else if (op >= 0xE0 && op <= 0xE3) {
        if (pos + 1 > avail) return 0;
        pos += 1;
        out->mnemonic = ZC_INSN_OTHER;
    } else if (op == 0xE8 || op == 0xE9) {
        if (pos + imm_sz > avail) return 0;
        int32_t rel = pfx66 ? read_s16(code + pos) : read_s32(code + pos);
        pos += imm_sz;
        out->mnemonic = (op == 0xE8) ? ZC_INSN_CALL : ZC_INSN_JMP;
        out->op_count = 1;
        out->imm_va = va + (uint32_t)pos + (uint32_t)rel;
        out->has_imm_va = true;
        out->ops[0] = make_imm_op(out->imm_va);
    } else if (op == 0xEB) {
        if (pos + 1 > avail) return 0;
        int32_t rel = read_s8(code + pos);
        pos += 1;
        out->mnemonic = ZC_INSN_JMP;
        out->op_count = 1;
        out->imm_va = va + (uint32_t)pos + (uint32_t)rel;
        out->has_imm_va = true;
        out->ops[0] = make_imm_op(out->imm_va);
    } else if (op == 0xF6 || op == 0xF7) {
        zc_x86_op_t rm;
        uint8_t grp = 0;
        int mlen = decode_modrm(code, avail, pos, pfx67, &rm, &grp);
        if (mlen < 0) return 0;
        pos += (size_t)mlen;
        if (grp == 0 || grp == 1) {
            size_t isz = (op == 0xF6) ? 1 : imm_sz;
            if (pos + isz > avail) return 0;
            pos += isz;
            out->mnemonic = ZC_INSN_TEST;
        } else {
            out->mnemonic = ZC_INSN_OTHER;
        }
    } else if (op == 0xFE || op == 0xFF) {
        zc_x86_op_t rm;
        uint8_t grp = 0;
        int mlen = decode_modrm(code, avail, pos, pfx67, &rm, &grp);
        if (mlen < 0) return 0;
        pos += (size_t)mlen;
        if (grp == 2) out->mnemonic = ZC_INSN_CALL;
        else if (grp == 4) out->mnemonic = ZC_INSN_JMP;
        else if (grp == 6) out->mnemonic = ZC_INSN_PUSH;
        else if (grp == 0) out->mnemonic = ZC_INSN_INC;
        else if (grp == 1) out->mnemonic = ZC_INSN_DEC;
        else out->mnemonic = ZC_INSN_OTHER;
        out->op_count = 1;
        out->ops[0] = rm;
    } else if (op == 0x87 || op == 0x8C || op == 0x8E || (op >= 0x91 && op <= 0x97) ||
               op == 0xC4 || op == 0xC5 || op == 0xD4 || op == 0xD5) {
        if (op == 0xD4 || op == 0xD5) { if (pos + 1 > avail) return 0; pos += 1; }
        else if (op < 0x91 || op > 0x97) {
            zc_x86_op_t rm; uint8_t r; int mlen = decode_modrm(code, avail, pos, pfx67, &rm, &r);
            if (mlen < 0) return 0;
            pos += (size_t)mlen;
        }
        out->mnemonic = ZC_INSN_OTHER;
    } else {
        return 0;
    }

    if (pos > 15) return 0;
    out->length = (uint8_t)pos;
    memcpy(out->bytes, code, pos);
    return (int)pos;
}
