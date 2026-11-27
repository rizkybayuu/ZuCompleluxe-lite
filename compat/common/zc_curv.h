#ifndef ZC_CURV_H
#define ZC_CURV_H

#include <stdint.h>

#define ZC_MAX_LEVELS 128
#define ZC_MAX_CURVES_CAP 10

typedef struct {
    float   x;
    float   y;
    float   arc_dist;
    uint8_t in_tunnel;
    uint8_t priority;
} ZcCurvPoint;

typedef struct {
    uint32_t     version;
    uint32_t     count;
    float        total_arc;
    ZcCurvPoint *pts;
} ZcCurv;

typedef struct {
    char id[64];
    char dispname[96];
    char image[96];
    int  gx;
    int  gy;
    int  num_curves;
    char curves[ZC_MAX_CURVES_CAP][96];
} ZcLevelDesc;

typedef struct {
    int         count;
    ZcLevelDesc levels[ZC_MAX_LEVELS];
} ZcLevelList;

int  zc_curv_load(const char *abs_path, ZcCurv *out);
void zc_curv_free(ZcCurv *c);
int  zc_curv_sample_at_dist(const ZcCurv *c, float dist, float *out_x, float *out_y, uint8_t *out_tunnel);

int  zc_levels_parse(const char *levels_xml_path, ZcLevelList *out);

#endif /* ZC_CURV_H */
