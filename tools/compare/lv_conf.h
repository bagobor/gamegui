/* LVGL 9.6 configuration for lvgl_bench.c: only what differs from lv_conf_template.h.
 * Every option left out keeps LVGL's default (lv_conf_internal.h). */
#ifndef LV_CONF_H
#define LV_CONF_H

#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB
#define LV_USE_OS LV_OS_PTHREAD     /* draw units run on threads */

/* build_lvgl.sh sets LV_DRAW_SW_DRAW_UNIT_CNT (1 or 8) and, for the NEON builds, LV_USE_DRAW_SW_ASM. */
#ifndef LV_DRAW_SW_DRAW_UNIT_CNT
#define LV_DRAW_SW_DRAW_UNIT_CNT 1
#endif
#define LV_DRAW_SW_SHADOW_CACHE_SIZE 64

#define LV_USE_FLOAT 1
#define LV_USE_LOG 1

#define LV_FONT_MONTSERRAT_24 1
#define LV_FONT_MONTSERRAT_28 1
#define LV_FONT_MONTSERRAT_32 1
#define LV_FONT_MONTSERRAT_48 1
#define LV_FONT_DEFAULT LV_FONT_DEFAULT_MONTSERRAT_28

#endif
