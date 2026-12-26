/* LVGL for the view: as RobustBoot's own screens (core/rb-ui/lv_conf.h). What is not set here is LVGL's default. */
#ifndef LV_CONF_H
#define LV_CONF_H
#define LV_COLOR_FORMAT_DEFAULT LV_COLOR_FORMAT_XRGB8888
#define LV_USE_STDLIB_MALLOC  LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING  LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB
#define LV_USE_OS LV_OS_PTHREAD
#define LV_DRAW_SW_DRAW_UNIT_CNT 2
#define LV_USE_DRAW_SW_ASM LV_DRAW_SW_ASM_NEON
#define LV_DPI_DEF 294
#define LV_DEF_REFR_PERIOD 16
#define LV_USE_LOG 0
#define LV_FONT_MONTSERRAT_14 0
#define LV_FONT_CUSTOM_DECLARE LV_FONT_DECLARE(rb_font_reg_30)
#define LV_FONT_DEFAULT &rb_font_reg_30
#define LV_USE_THEME_DEFAULT 1
#define LV_THEME_DEFAULT_DARK 1
#endif
