#include "zc_pe_verifier.h"
#include <stdio.h>
#include <string.h>

bool zc_verify_pe_integrity(
    const zc_pe_t *target_pe,
    const zc_pe_t *vanilla_pe,
    bool is_lite,
    zc_verify_result_t *out_result,
    zc_log_fn logger
) {
    (void)is_lite;
    if (out_result) memset(out_result, 0, sizeof(zc_verify_result_t));
    if (!target_pe || !target_pe->nt) return false;

    int errors = 0;
    char log_buf[512];

    if (logger) logger("=== PE ARCHITECTURE & INTEGRITY VERIFIER ===");

    /* 1. Check Section Permissions: W^X Enforcement */
    for (WORD i = 0; i < target_pe->num_sections; ++i) {
        const IMAGE_SECTION_HEADER *sec = &target_pe->sections[i];
        char sec_name[9] = {0};
        memcpy(sec_name, sec->Name, 8);

        bool w = (sec->Characteristics & IMAGE_SCN_MEM_WRITE) != 0;
        bool x = (sec->Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0;
        bool r = (sec->Characteristics & IMAGE_SCN_MEM_READ) != 0;

        char access[4] = {0};
        int ap = 0;
        if (r) access[ap++] = 'R';
        if (w) access[ap++] = 'W';
        if (x) access[ap++] = 'X';

        snprintf(log_buf, sizeof(log_buf), "  [%-8s] VA:0x%08X  VSz:0x%08X  RawSz:0x%06X  [%s]",
                 sec_name,
                 (unsigned)(target_pe->image_base + sec->VirtualAddress),
                 (unsigned)sec->Misc.VirtualSize,
                 (unsigned)sec->SizeOfRawData,
                 access);
        if (logger) logger(log_buf);

        if (w && x && strcmp(sec_name, "GARR") != 0) {
            snprintf(log_buf, sizeof(log_buf), "  [FAIL] Section '%s' violates W^X (Writable and Executable: 0x%08X)!",
                     sec_name, (unsigned)sec->Characteristics);
            if (logger) logger(log_buf);
            errors++;
        }
    }

    /* 2. Check .rdata is strictly Read-Only */
    IMAGE_SECTION_HEADER *rdata = zc_pe_find_section(target_pe, ".rdata");
    if (rdata) {
        if (rdata->Characteristics & IMAGE_SCN_MEM_WRITE) {
            if (logger) logger("  [FAIL] Section .rdata is WRITABLE! Expected read-only.");
            errors++;
        } else {
            if (logger) logger("  [PASS] Section .rdata is strictly read-only.");
        }
    }

    /* 3. Check Entry Point matches Vanilla */
    if (vanilla_pe && vanilla_pe->nt) {
        DWORD target_ep = target_pe->nt->OptionalHeader.AddressOfEntryPoint;
        DWORD vanilla_ep = vanilla_pe->nt->OptionalHeader.AddressOfEntryPoint;
        if (target_ep != vanilla_ep) {
            snprintf(log_buf, sizeof(log_buf), "  [FAIL] Entry Point mismatch! Target: 0x%08X, Vanilla: 0x%08X",
                     (unsigned)target_ep, (unsigned)vanilla_ep);
            if (logger) logger(log_buf);
            errors++;
        } else {
            snprintf(log_buf, sizeof(log_buf), "  [PASS] Entry Point matches vanilla PopCap executable (0x%08X).",
                     (unsigned)(target_pe->image_base + target_ep));
            if (logger) logger(log_buf);
        }
    }

    /* 4. Check PE Checksum */
    DWORD calculated_checksum = zc_pe_compute_checksum(target_pe->data, target_pe->size, target_pe->pe_offset);
    if (target_pe->nt->OptionalHeader.CheckSum != calculated_checksum) {
        snprintf(log_buf, sizeof(log_buf), "  [WARN] Checksum mismatch (Header: 0x%08X, Calculated: 0x%08X). Updating...",
                 (unsigned)target_pe->nt->OptionalHeader.CheckSum, (unsigned)calculated_checksum);
        if (logger) logger(log_buf);
    } else {
        snprintf(log_buf, sizeof(log_buf), "  [PASS] Valid Microsoft PE Checksum: 0x%08X", (unsigned)calculated_checksum);
        if (logger) logger(log_buf);
    }

    if (out_result) {
        out_result->passed = (errors == 0);
        out_result->error_count = errors;
    }

    return (errors == 0);
}
