#ifndef ZC_X86_H
#define ZC_X86_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ZC_REG_NONE = -1,
    ZC_REG_EAX = 0,
    ZC_REG_ECX = 1,
    ZC_REG_EDX = 2,
    ZC_REG_EBX = 3,
    ZC_REG_ESP = 4,
    ZC_REG_EBP = 5,
    ZC_REG_ESI = 6,
    ZC_REG_EDI = 7
} zc_x86_reg_t;

typedef enum {
    ZC_OP_NONE = 0,
    ZC_OP_REG,
    ZC_OP_IMM,
    ZC_OP_MEM
} zc_x86_op_type_t;

typedef enum {
    ZC_INSN_INVALID = 0,
    ZC_INSN_OTHER,
    ZC_INSN_MOV,
    ZC_INSN_LEA,
    ZC_INSN_ADD,
    ZC_INSN_SUB,
    ZC_INSN_IMUL,
    ZC_INSN_CMP,
    ZC_INSN_TEST,
    ZC_INSN_XOR,
    ZC_INSN_INC,
    ZC_INSN_DEC,
    ZC_INSN_PUSH,
    ZC_INSN_POP,
    ZC_INSN_CALL,
    ZC_INSN_JMP,
    ZC_INSN_JCC,
    ZC_INSN_RET,
    ZC_INSN_FCOMP,
    ZC_INSN_NOP
} zc_x86_mnemonic_t;

typedef struct {
    zc_x86_op_type_t type;
    zc_x86_reg_t reg;
    zc_x86_reg_t base;
    zc_x86_reg_t index;
    uint8_t scale;
    int32_t disp;
    uint32_t imm;
} zc_x86_op_t;

typedef struct {
    uint32_t address;
    uint8_t length;
    uint8_t bytes[16];
    zc_x86_mnemonic_t mnemonic;
    uint8_t jcc_cc;      /* 0..15 for 0x70..0x7F / 0x0F 0x80..0x8F */
    uint8_t op_size;     /* 1, 2, or 4 */
    uint8_t op_count;
    zc_x86_op_t ops[2];
    uint32_t imm_va;     /* Resolved branch target VA for call/jmp/jcc */
    bool has_imm_va;
} zc_x86_insn_t;

/* Decode a single 32-bit x86 instruction at code[0..avail-1] with virtual address va.
 * Returns decoded byte length (1..15) or 0 if invalid/truncated. */
int zc_x86_decode(const uint8_t *code, size_t avail, uint32_t va, zc_x86_insn_t *out);

#ifdef __cplusplus
}
#endif

#endif /* ZC_X86_H */
