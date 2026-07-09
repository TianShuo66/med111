#ifndef MED_ITEM_DB_H
#define MED_ITEM_DB_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*============================================================================
 * Med-Vortex 医疗耗材品名数据库
 *
 * 功能:
 *  - 存储 1000+ 条医疗耗材品名、别名、拼音
 *  - 支持模糊查询 (Levenshtein 相似度匹配)
 *  - 数据存储在 PSRAM (节省 SRAM)
 *  - 返回耗材所在柜号
 *============================================================================*/

/* 耗材条目 (PSRAM 存储) */
typedef struct {
    uint16_t    item_id;        /* 耗材ID (与UART协议一致) */
    const char *name_cn;        /* 中文名 */
    const char *name_pinyin;    /* 拼音 (空格分隔) */
    const char *alias;          /* 别名 (可选, 用|分隔多个) */
    uint8_t     cabinet_num;    /* 柜号 (1/2/3) */
    uint8_t     row;            /* 格子排号 (1起), 0表示未知 */
    uint8_t     col;            /* 格子列号 (1起), 0表示未知 */
    const char *category;       /* 分类 (如 "纱布类", "注射器类") */
} med_item_db_entry_t;

/* 查询结果 */
typedef struct {
    uint16_t    item_id;
    const char *name_cn;
    uint8_t     cabinet_num;
    uint8_t     row;
    uint8_t     col;
    int         match_score;    /* 匹配分数 0-100 */
} med_item_query_result_t;

/**
 * @brief 初始化耗材数据库 (从 Flash 加载到 PSRAM)
 * @return true=成功
 */
bool med_item_db_init(void);

/**
 * @brief 根据品名查询耗材位置 (模糊匹配)
 * @param query 查询文本 (中文或拼音)
 * @param result 输出结果
 * @param min_score 最低匹配分数阈值 (建议 60)
 * @return true=找到匹配
 */
bool med_item_db_find(const char *query, med_item_query_result_t *result, int min_score);

/**
 * @brief 精确查询 (通过 item_id)
 * @param item_id 耗材ID
 * @return 耗材条目指针, 未找到返回 NULL
 */
const med_item_db_entry_t* med_item_db_get_by_id(uint16_t item_id);

/**
 * @brief 获取数据库统计信息
 * @param total_items 输出总条目数
 * @param psram_usage 输出 PSRAM 占用 (bytes)
 */
void med_item_db_get_stats(int *total_items, size_t *psram_usage);

#ifdef __cplusplus
}
#endif

#endif /* MED_ITEM_DB_H */
