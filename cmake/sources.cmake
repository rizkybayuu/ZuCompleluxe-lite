# Explicit C source and header lists for ZuCompleluxe (Full Edition).
# Sidecar DLLs inject into Zuma.exe (32-bit x86 PE); zumareshandler.dll.c includes
# src/zrh_layout.c inline rather than linking it as a separate translation unit.

set(ZC_APP_SOURCES
    src/app/zc_main.c
    src/app/zc_clay_ui.c
    src/app/zc_config.c
    src/app/zc_menu.c
    src/app/zc_tls12_http.c
    src/app/zc_update.c
    src/app/zc_pe_patcher.c
    src/app/zc_pe_core.c
    src/app/zc_pe_upx.c
    src/app/zc_x86.c
    src/app/zc_site_resolver.c
    src/app/zc_pe_stages.c
    src/app/zc_pe_stages_ext.c
    src/app/zc_pe_verifier.c
    src/app/zc_resource.c
    src/app/zc_asset_patcher.c
    src/app/zc_image_scaler.c
    src/app/zc_proc_assets.c
)

set(ZC_APP_HEADERS
    src/app/clay.h
    src/app/zc_asset_patcher.h
    src/app/zc_clay_ui.h
    src/app/zc_color_tables.h
    src/app/zc_config.h
    src/app/zc_image_scaler.h
    src/app/zc_menu.h
    src/app/zc_pe_core.h
    src/app/zc_pe_patcher.h
    src/app/zc_pe_stages.h
    src/app/zc_pe_stages_int.h
    src/app/zc_pe_upx.h
    src/app/zc_pe_verifier.h
    src/app/zc_proc_assets.h
    src/app/zc_proc_recipes.h
    src/app/zc_resource.h
    src/app/zc_site_resolver.h
    src/app/zc_tls12_http.h
    src/app/zc_tls12_trust_anchors.h
    src/app/zc_update.h
    src/app/zc_x86.h
)

set(ZC_SIDECAR_SHARED_HEADERS
    src/zrh_layout.h
    src/zuma_abi.h
    src/zuma_hook_util.h
    src/zuma_rotator.h
    src/zumablends.h
    src/zumacolorblind.h
    src/zumacolorramp.h
    src/zumacustompath.h
    src/zumaextraoption.h
    src/zumaextraskin.h
    src/zumaoverlay.h
    src/zumapriority.h
    src/zumatransition.h
    src/zumatransition_math.h
    src/zumawebp_player.h
    src/zumawebploader.h
    src/zumawebpplayer.h
)
