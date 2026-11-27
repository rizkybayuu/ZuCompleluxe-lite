#ifndef ZUMA_LINUX_ERROR_UI_H
#define ZUMA_LINUX_ERROR_UI_H

#ifdef __cplusplus
extern "C" {
#endif

void zc_linux_show_error_report(const char *title, const char *summary,
                                const char *crash_path, const char *report_text,
                                int is_lite);

#ifdef __cplusplus
}
#endif

#endif /* ZUMA_LINUX_ERROR_UI_H */
