#ifndef ZC_PE_STAGES_H
#define ZC_PE_STAGES_H

#include "zc_pe_core.h"
#include "zc_site_resolver.h"
#include "zc_pe_upx.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Applies the full ZuCompleluxe dynamic PE patch pipeline in-memory onto `pe`:
 *   Full (10 stages): Imports -> ExtraColor -> AnimHook -> ExtraPath S1 -> ExtraPath S2
 *                     -> CustomMap -> ZCCredit -> TestingKit -> PrioLayer -> CustomRes
 *   Lite (6 stages):  Imports -> CustomMap -> ZCCredit -> TestingKit -> PrioLayer -> CustomRes
 *
 * Uses only dynamically resolved addresses in `sites` (zero hardcoded VAs).
 * `target_has_zumares_file` controls adaptive Case A / B / C GARR & zumares.dll handling.
 */
bool zc_pe_apply_all_stages(
    zc_pe_t *pe,
    const zc_resolved_sites_t *sites,
    bool is_lite,
    bool target_has_zumares_file,
    int target_w,
    int target_h,
    zc_upx_log_fn logger,
    char *err_buf,
    size_t err_buf_sz
);

#ifdef __cplusplus
}
#endif

#endif /* ZC_PE_STAGES_H */
