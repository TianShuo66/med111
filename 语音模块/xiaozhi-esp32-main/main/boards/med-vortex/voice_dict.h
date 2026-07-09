#ifndef _VOICE_DICT_H_
#define _VOICE_DICT_H_

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/*============================================================================
 * Med-Vortex 本地语音字典
 * 所有常量数据使用 EXT_RAM_ATTR 修饰，加载至 PSRAM
 *============================================================================*/

/* ---- 用户鉴权映射 (UserMap) ---- */
typedef struct {
    uint16_t    user_id;        /* 医护工号 */
    const char *name;           /* 姓名(UTF-8) */
    uint8_t     auth_level;     /* 权限等级: 0=无权限, 1=普通, 2=管制 */
} med_user_entry_t;

extern const med_user_entry_t g_user_map[];
extern const size_t            g_user_map_size;

/* 根据 user_id 查询用户, 未找到返回 NULL */
const med_user_entry_t* med_user_lookup(uint16_t user_id);

/* ---- 耗材品名映射 (ItemMap) ---- */
typedef struct {
    uint16_t    item_id;        /* 耗材编号 */
    const char *name;           /* 品名(UTF-8) */
    const char *pinyin;         /* 拼音关键词, 用于语音模糊匹配 */
    uint8_t     is_controlled;  /* 是否管制品: 0=普通, 1=管制 */
} med_item_entry_t;

extern const med_item_entry_t g_item_map[];
extern const size_t            g_item_map_size;

/* 根据 item_id 查询耗材, 未找到返回 NULL */
const med_item_entry_t* med_item_lookup(uint16_t item_id);

/* 根据名称关键词模糊查询, 返回第一个匹配项, 未找到返回 NULL */
const med_item_entry_t* med_item_search_by_name(const char *keyword);

/* ---- SPD 标准提示语 (StatusMap) ---- */
typedef enum {
    MED_STATUS_AUTH_OK = 0,             /* 权限确认，请取药 */
    MED_STATUS_AUTH_FAIL,               /* 权限不足，严禁开启 */
    MED_STATUS_TIMEOUT,                 /* 操作超时，请重新唤醒 */
    MED_STATUS_OP_DONE,                 /* 操作结束 */
    MED_STATUS_PLEASE_SWIPE,            /* 请刷权限卡 */
    MED_STATUS_QUERYING,                /* 正在查询中，请稍后 */
    MED_STATUS_RFID_ANOMALY,            /* 检测到物料异常 */
    MED_STATUS_WEIGHT_PREFIX,           /* 当前重量为 */
    MED_STATUS_REMAIN_PREFIX,           /* 当前余量为 */
    MED_STATUS_TEMP_PREFIX,             /* 当前温度 */
    MED_STATUS_HUMID_PREFIX,            /* 湿度 */
    MED_STATUS_ITEM_LOCATION_PREFIX,    /* 存放于 */
    MED_STATUS_ITEM_LOCATION_SUFFIX,    /* 号柜 */
    MED_STATUS_LIST_PREFIX,             /* 清单如下 */
    MED_STATUS_LIST_CONJUNCTION,        /* 以及 */
    MED_STATUS_LOW_STOCK,               /* 余量不足，请及时补货 */
    MED_STATUS_REBOOTING,               /* 正在重启 */
    MED_STATUS_WELCOME,                 /* 系统就绪 */
    MED_STATUS_GRAM,                    /* 克 */
    MED_STATUS_KG,                      /* 公斤 */
    MED_STATUS_COUNT,
} med_status_id_t;

extern const char *g_status_map[];
extern const size_t g_status_map_size;

/* 获取状态提示语 */
const char* med_status_get(med_status_id_t id);

#ifdef __cplusplus
}
#endif

#endif /* _VOICE_DICT_H_ */
