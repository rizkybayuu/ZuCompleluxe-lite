#ifndef ZC_PE_VERIFIER_H
#define ZC_PE_VERIFIER_H

#include "zc_pe_core.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*zc_log_fn)(const char *msg);

typedef struct {
    bool passed;
    int error_count;
    char error_log[2048];
} zc_verify_result_t;

bool zc_verify_pe_integrity(
    const zc_pe_t *target_pe,
    const zc_pe_t *vanilla_pe,
    bool is_lite,
    zc_verify_result_t *out_result,
    zc_log_fn logger
);

#ifdef __cplusplus
}
#endif

#endif /* ZC_PE_VERIFIER_H */
