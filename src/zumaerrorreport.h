#ifndef ZUMA_ERROR_REPORT_H
#define ZUMA_ERROR_REPORT_H

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

int  WINAPI ZER_IsActive(void);
void WINAPI ZER_ShowReportA(const char *title, const char *summary, const char *report_text);

#ifdef __cplusplus
}
#endif

#endif /* ZUMA_ERROR_REPORT_H */
