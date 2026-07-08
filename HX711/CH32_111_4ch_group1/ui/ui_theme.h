/**
 * @file    ui_theme.h
 * @brief   UI主题: 配色方案、公共样式、图标Unicode
 *          深海医疗蓝黑配色 + 医疗级清晰度
 */
#ifndef __UI_THEME_H
#define __UI_THEME_H

#include "lvgl.h"

/* =========================================================================
 * 配色方案
 * ========================================================================= */

/* 背景色 */
#define UI_COLOR_BG_DARK        lv_color_hex(0x0D1B2A)  /* 深海蓝黑 主背景 */
#define UI_COLOR_BG_CARD        lv_color_hex(0x162535)  /* 卡片背景 */
#define UI_COLOR_BG_CARD2       lv_color_hex(0x1E3045)  /* 次级卡片 */
#define UI_COLOR_BG_TOPBAR      lv_color_hex(0x0A1520)  /* 顶栏背景 */
#define UI_COLOR_BG_NAV         lv_color_hex(0x0A1520)  /* 底栏背景 */

/* 主题色 */
#define UI_COLOR_ACCENT         lv_color_hex(0x00B4D8)  /* 青蓝强调色 */
#define UI_COLOR_ACCENT_DIM     lv_color_hex(0x007A9A)  /* 暗青蓝 */
#define UI_COLOR_ACCENT_LIGHT   lv_color_hex(0x48CAE4)  /* 浅青蓝 */

/* 语义色 */
#define UI_COLOR_GREEN          lv_color_hex(0x06D6A0)  /* 正常/在线 */
#define UI_COLOR_GREEN_DIM      lv_color_hex(0x047A5B)  /* 暗绿 */
#define UI_COLOR_YELLOW         lv_color_hex(0xFFD166)  /* 预警/注意 */
#define UI_COLOR_YELLOW_DIM     lv_color_hex(0xAA8A44)  /* 暗黄 */
#define UI_COLOR_RED            lv_color_hex(0xEF476F)  /* 报警/异常 */
#define UI_COLOR_RED_DIM        lv_color_hex(0x9E2F4A)  /* 暗红 */
#define UI_COLOR_ORANGE         lv_color_hex(0xFB8500)  /* 橙色警示 */

/* 文字色 */
#define UI_COLOR_TEXT_PRI       lv_color_hex(0xE8F4FD)  /* 主文字 */
#define UI_COLOR_TEXT_SEC       lv_color_hex(0x8BABC7)  /* 次要文字 */
#define UI_COLOR_TEXT_DIM       lv_color_hex(0x4A6A8A)  /* 暗文字 */
#define UI_COLOR_TEXT_ACCENT    lv_color_hex(0x00B4D8)  /* 强调文字 */

/* 边框 */
#define UI_COLOR_BORDER         lv_color_hex(0x1E3A5F)  /* 普通边框 */
#define UI_COLOR_BORDER_ACTIVE  lv_color_hex(0x00B4D8)  /* 激活边框 */

/* =========================================================================
 * 透明度常量
 * ========================================================================= */
#define UI_OPA_FULL     LV_OPA_100
#define UI_OPA_HIGH     LV_OPA_80
#define UI_OPA_MED      LV_OPA_50
#define UI_OPA_LOW      LV_OPA_30
#define UI_OPA_NONE     LV_OPA_TRANSP

/* =========================================================================
 * 圆角半径
 * ========================================================================= */
#define UI_RADIUS_SM    6
#define UI_RADIUS_MD    10
#define UI_RADIUS_LG    16
#define UI_RADIUS_XL    24
#define UI_RADIUS_FULL  LV_RADIUS_CIRCLE

/* =========================================================================
 * 间距
 * ========================================================================= */
#define UI_PAD_SM   6
#define UI_PAD_MD   10
#define UI_PAD_LG   16
#define UI_PAD_XL   24

/* =========================================================================
 * 字体 (需在 lv_conf.h 中开启对应字体)
 * 说明: 必须开启支持中文的字体，建议使用 lv_font_simsun 或自定义字体
 *       下面以 LVGL 内置字体为示例，项目中需替换为中文字体
 * ========================================================================= */
#define UI_FONT_SMALL   (&lv_font_montserrat_14)
#define UI_FONT_BODY    (&lv_font_montserrat_16)
#define UI_FONT_TITLE   (&lv_font_montserrat_20)
#define UI_FONT_LARGE   (&lv_font_montserrat_28)
#define UI_FONT_XLARGE  (&lv_font_montserrat_36)
/* 中文字体 - 项目需提供，如: extern lv_font_t zh_16; */
/* #define UI_FONT_ZH_SM   (&zh_14) */
/* #define UI_FONT_ZH      (&zh_16) */
/* #define UI_FONT_ZH_LG   (&zh_20) */

/* =========================================================================
 * 图标 Unicode (使用 FontAwesome / 自定义符号字体)
 * 若无图标字体，可用ASCII字符替代显示
 * ========================================================================= */
#define UI_ICON_OVERVIEW    "\xEF\x80\xAB"   /* fa-dashboard */
#define UI_ICON_WEIGHT      "\xEF\x81\xA7"   /* fa-balance-scale */
#define UI_ICON_RFID        "\xEF\x87\x9B"   /* fa-id-card */
#define UI_ICON_ENV         "\xEF\x81\x98"   /* fa-thermometer */
#define UI_ICON_VOICE       "\xEF\x84\xA1"   /* fa-microphone */
#define UI_ICON_LED         "\xEF\x83\xAB"   /* fa-lightbulb */
#define UI_ICON_INVENTORY   "\xEF\x81\xBC"   /* fa-cubes */
#define UI_ICON_TREND       "\xEF\x82\x80"   /* fa-chart-line */
#define UI_ICON_LOG         "\xEF\x81\xAB"   /* fa-list */
#define UI_ICON_UDISK       "\xEF\x82\xA0"   /* fa-usb */
#define UI_ICON_NETWORK     "\xEF\x87\xBF"   /* fa-wifi */
#define UI_ICON_COMM        "\xEF\x82\x93"   /* fa-exchange */
#define UI_ICON_LOCK        "\xEF\x80\xA3"   /* fa-lock */
#define UI_ICON_SETTINGS    "\xEF\x80\x93"   /* fa-cog */

/* 状态图标 (ASCII安全替代) */
#define UI_SYMBOL_OK        LV_SYMBOL_OK
#define UI_SYMBOL_WARN      LV_SYMBOL_WARNING
#define UI_SYMBOL_ERR       LV_SYMBOL_CLOSE
#define UI_SYMBOL_LOCK      LV_SYMBOL_LOCK
#define UI_SYMBOL_UNLOCK    LV_SYMBOL_SETTINGS

/* =========================================================================
 * 公共样式创建函数
 * ========================================================================= */

/**
 * @brief 应用卡片样式到对象
 * @param obj 目标对象
 */
static inline void ui_apply_card_style(lv_obj_t *obj)
{
    lv_obj_set_style_bg_color(obj, UI_COLOR_BG_CARD, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(obj, UI_COLOR_BORDER, 0);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_radius(obj, UI_RADIUS_MD, 0);
    lv_obj_set_style_pad_all(obj, UI_PAD_MD, 0);
}

/**
 * @brief 应用强调卡片样式（带左侧彩条）
 */
static inline void ui_apply_card_accent(lv_obj_t *obj, lv_color_t color)
{
    lv_obj_set_style_bg_color(obj, UI_COLOR_BG_CARD, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(obj, color, 0);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_border_side(obj, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_border_left_width(obj, 3, 0);
    lv_obj_set_style_radius(obj, UI_RADIUS_MD, 0);
    lv_obj_set_style_pad_all(obj, UI_PAD_MD, 0);
}

/**
 * @brief 创建标准标签 (主要文字)
 */
static inline lv_obj_t *ui_create_label(lv_obj_t *parent,
                                         const char *text,
                                         lv_color_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, color, 0);
    lv_obj_set_style_text_font(label, UI_FONT_BODY, 0);
    return label;
}

/**
 * @brief 创建大数值标签
 */
static inline lv_obj_t *ui_create_value_label(lv_obj_t *parent,
                                               const char *text)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, UI_COLOR_TEXT_PRI, 0);
    lv_obj_set_style_text_font(label, UI_FONT_LARGE, 0);
    return label;
}

/* =========================================================================
 * 呼吸灯动画参数
 * ========================================================================= */
#define UI_BREATH_PERIOD_MS     2000   /* 呼吸周期 2秒 */
#define UI_ANIM_SWIPE_MS        300    /* 页面切换动画 300ms */
#define UI_ANIM_FADE_MS         200    /* 淡入淡出 200ms */
#define UI_ANIM_NUM_MS          400    /* 数值滚动动画 400ms */
#define UI_ANIM_BTN_MS          150    /* 按钮反馈 150ms */

#endif /* __UI_THEME_H */
