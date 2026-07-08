/**
 * @file    ui_data.h
 * @brief   全局UI数据结构定义 - 汇聚所有传感器与系统状态
 *          适配: CH32V307 + LVGL v8.x + 7寸横屏 800x480
 */
#ifndef __UI_DATA_H
#define __UI_DATA_H

#include "lvgl.h"
#include <stdint.h>
#include <stdbool.h>

/* =========================================================================
 * 屏幕分辨率
 * ========================================================================= */
#define UI_SCREEN_W     800
#define UI_SCREEN_H     480
#define UI_NAV_H        50      /* 底部导航栏高度 */
#define UI_TOPBAR_H     40      /* 顶部状态栏高度 */
#define UI_PAGE_H       (UI_SCREEN_H - UI_NAV_H - UI_TOPBAR_H)
#define UI_PAGE_W       UI_SCREEN_W

/* =========================================================================
 * 储位数量
 * ========================================================================= */
#define SLOT_COUNT      6       /* 储位数量，可按需扩展 */

/* =========================================================================
 * 储位状态
 * ========================================================================= */
typedef enum {
    SLOT_STATUS_NORMAL  = 0,    /* 正常 */
    SLOT_STATUS_LOW     = 1,    /* 低余量 (<20%) */
    SLOT_STATUS_EMPTY   = 2,    /* 空 */
    SLOT_STATUS_ALARM   = 3,    /* 异常 */
} slot_status_t;

/* 单个储位数据 */
typedef struct {
    uint8_t  id;                /* 储位编号 1~6 */
    char     name[16];          /* 储位名称，如 "生理盐水" */
    char     unit[8];           /* 单位, "ml" / "个" / "mg" */
    float    weight_g;          /* 实时重量 (g) */
    float    unit_weight_g;     /* 单件重量 (g/件 或 g/ml) */
    uint16_t quantity;          /* 换算数量 */
    float    remain_pct;        /* 余量百分比 0.0~1.0 */
    float    capacity_g;        /* 满载重量 (g) */
    bool     lock_open;         /* 锁具状态: true=开启 */
    bool     rfid_match;        /* RFID标签匹配 */
    slot_status_t status;       /* 储位状态 */
} slot_data_t;

/* =========================================================================
 * RFID 状态
 * ========================================================================= */
typedef enum {
    RFID_STATUS_IDLE     = 0,   /* 空闲 */
    RFID_STATUS_MATCH    = 1,   /* 匹配 */
    RFID_STATUS_MISMATCH = 2,   /* 不匹配 - 触发报警 */
    RFID_STATUS_ERROR    = 3,   /* 读卡错误 */
} rfid_status_t;

typedef struct {
    rfid_status_t status;
    uint8_t       last_card_id[4];
    uint32_t      total_reads;
    uint32_t      error_count;
    bool          alarm_active;    /* 违规报警激活 */
    char          last_card_str[12]; /* "AA:BB:CC:DD" */
} rfid_state_t;

/* =========================================================================
 * 温湿度状态
 * ========================================================================= */
typedef struct {
    float    temperature;        /* 摄氏度 */
    float    humidity;           /* 相对湿度 % */
    float    temp_min;           /* 安全下限 */
    float    temp_max;           /* 安全上限 */
    float    humi_min;           /* 湿度下限 */
    float    humi_max;           /* 湿度上限 */
    bool     temp_alarm;         /* 温度超限 */
    bool     humi_alarm;         /* 湿度超限 */
} env_state_t;

/* =========================================================================
 * WS2812 灯光状态
 * ========================================================================= */
typedef enum {
    LED_MODE_NORMAL  = 0,        /* 蓝灯 - 正常 */
    LED_MODE_WARN    = 1,        /* 黄灯 - 预警 */
    LED_MODE_ALARM   = 2,        /* 红灯 - 报警 */
} led_mode_t;

typedef struct {
    led_mode_t mode;
    uint8_t    brightness;       /* 亮度 0~255 */
} led_state_t;

/* =========================================================================
 * 语音交互状态
 * ========================================================================= */
#define VOICE_CMD_MAX       8    /* 最近指令记录数量 */
#define VOICE_CMD_LEN       32   /* 指令文本最大长度 */

typedef enum {
    VOICE_STATUS_OFFLINE = 0,
    VOICE_STATUS_ONLINE  = 1,
    VOICE_STATUS_ACTIVE  = 2,    /* 正在处理指令 */
} voice_status_t;

typedef struct {
    voice_status_t status;
    char           last_cmd[VOICE_CMD_LEN];
    char           cmd_history[VOICE_CMD_MAX][VOICE_CMD_LEN];
    uint8_t        cmd_count;
} voice_state_t;

/* =========================================================================
 * 网络与 MQTT 状态
 * ========================================================================= */
typedef enum {
    NET_STATUS_DISCONNECTED = 0,
    NET_STATUS_CONNECTED    = 1,
    NET_STATUS_ERROR        = 2,
} net_status_t;

typedef struct {
    net_status_t eth_status;
    net_status_t mqtt_status;
    uint8_t      ip[4];          /* 本机IP */
    uint8_t      server_ip[4];   /* MQTT服务器IP */
    uint32_t     tx_packets;     /* 上传包数 */
    uint32_t     rx_packets;     /* 接收包数 */
    uint32_t     tx_errors;      /* 发送错误 */
} net_state_t;

/* =========================================================================
 * 双芯片通信状态
 * ========================================================================= */
typedef struct {
    bool     ch32_to_esp32_ok;   /* CH32→ESP32通信正常 */
    bool     esp32_to_ch32_ok;   /* ESP32→CH32通信正常 */
    uint32_t rx_frames;          /* 接收帧数 */
    uint32_t tx_frames;          /* 发送帧数 */
    uint32_t rx_errors;          /* 接收错误 */
    uint32_t last_rx_ms;         /* 最后接收时间 (ms) */
} comm_state_t;

/* =========================================================================
 * U 盘状态
 * ========================================================================= */
typedef enum {
    UDISK_STATUS_ABSENT   = 0,   /* 未插入 */
    UDISK_STATUS_MOUNTED  = 1,   /* 已挂载 */
    UDISK_STATUS_BUSY     = 2,   /* 正在写入 */
    UDISK_STATUS_ERROR    = 3,   /* 错误 */
} udisk_status_t;

typedef struct {
    udisk_status_t status;
    uint32_t       log_count;    /* 本地日志条数 */
    uint32_t       free_kb;      /* U盘剩余空间 KB */
    bool           export_done;  /* 最近一次导出是否完成 */
} udisk_state_t;

/* =========================================================================
 * 操作日志条目
 * ========================================================================= */
#define LOG_ENTRY_MAX       64
#define LOG_TEXT_LEN        48

typedef enum {
    LOG_TYPE_PICKUP  = 0,        /* 领用操作 */
    LOG_TYPE_ALARM   = 1,        /* 报警事件 */
    LOG_TYPE_SYSTEM  = 2,        /* 系统事件 */
} log_type_t;

typedef struct {
    log_type_t type;
    char       time_str[20];     /* "2025-01-15 14:30:22" */
    char       text[LOG_TEXT_LEN];
} log_entry_t;

/* =========================================================================
 * 消耗趋势数据 (近7天 × 6储位)
 * ========================================================================= */
#define TREND_DAYS      7
typedef struct {
    float    daily_consume[SLOT_COUNT][TREND_DAYS]; /* 每日消耗量(g) */
    char     day_labels[TREND_DAYS][8];             /* "01-15" */
} trend_data_t;

/* =========================================================================
 * 系统设置
 * ========================================================================= */
typedef struct {
    uint8_t  brightness;         /* 屏幕亮度 0~100 */
    uint8_t  touch_sensitivity;  /* 触控灵敏度 1~5 */
    char     time_str[20];       /* 当前时间字符串 */
    bool     auto_lock_screen;   /* 自动息屏 */
} sys_settings_t;

/* =========================================================================
 * 全局 UI 状态 (单例)
 * ========================================================================= */
typedef struct {
    /* 储位数据 */
    slot_data_t  slots[SLOT_COUNT];

    /* 各子系统状态 */
    rfid_state_t  rfid;
    env_state_t   env;
    led_state_t   led;
    voice_state_t voice;
    net_state_t   net;
    comm_state_t  comm;
    udisk_state_t udisk;
    trend_data_t  trend;

    /* 日志 */
    log_entry_t   log_entries[LOG_ENTRY_MAX];
    uint8_t       log_count;

    /* 系统设置 */
    sys_settings_t settings;

    /* 全局报警标志 */
    bool          any_alarm;     /* 任意报警激活 */
    bool          any_warn;      /* 任意预警激活 */

    /* 时间戳 */
    char          datetime_str[20]; /* "2025-01-15 14:30:22" */
} ui_global_data_t;

/* 全局数据实例声明 */
extern ui_global_data_t g_ui_data;

/* =========================================================================
 * 初始化与数据更新接口
 * ========================================================================= */
void ui_data_init(void);
void ui_data_update_slot(uint8_t slot_idx, float weight_g);
void ui_data_add_log(log_type_t type, const char *time_str, const char *text);

#endif /* __UI_DATA_H */
