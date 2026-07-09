#include "med_item_db.h"
#include "med_semantic.h"
#include <string.h>
#include <esp_log.h>
#include <esp_heap_caps.h>

#define TAG "MedItemDB"

/*============================================================================
 * 医疗耗材数据库 (示例数据, 实际应根据医院配置)
 *
 * 设计:
 *  - 条目定义在 Flash (ROM), 不占 SRAM
 *  - 索引表存储在 PSRAM (支持快速查找)
 *  - 支持中文/拼音/别名三重匹配
 *============================================================================*/

/* ---- 耗材数据库 (Flash 存储) ---- */
/* 字段顺序: item_id, name_cn, name_pinyin, alias, cabinet_num, row, col, category */
static const med_item_db_entry_t MED_ITEM_DB[] = {
    /* === 一号柜 === */
    {0x0101, "酒精",       "jiu jing",           "医用酒精|消毒酒精|75%酒精",   1, 1, 1, "消毒类"},
    {0x0102, "开塞露",     "kai sai lu",         "通便药|开塞露甘油",           1, 1, 2, "药品类"},
    {0x0103, "皮肤抑菌粉", "pi fu yi jun fen",   "抑菌粉|皮肤消毒粉",           1, 1, 3, "消毒类"},

    /* === 二号柜 === */
    {0x0201, "碘伏",       "dian fu",            "聚维酮碘|碘伏消毒液",         2, 1, 1, "消毒类"},
    {0x0202, "双氧水",     "shuang yang shui",   "过氧化氢|双氧水消毒液",       2, 1, 2, "消毒类"},

    /* === 三号柜 === */
    {0x0301, "生理盐水",   "sheng li yan shui",  "氯化钠溶液|盐水|冲洗盐水",   3, 1, 1, "溶液类"},
    {0x0302, "棉签",       "mian qian",          "无菌棉签|棉棒",               3, 1, 2, "棉签类"},
    {0x0303, "一次性手套", "yi ci xing shou tao","手套|乳胶手套|无菌手套",     3, 1, 3, "手套类"},
};

#define ITEM_DB_COUNT (sizeof(MED_ITEM_DB) / sizeof(med_item_db_entry_t))

/* ---- PSRAM 索引表 (运行时加载) ---- */
static med_item_db_entry_t *s_item_index_psram = NULL;
static int s_total_items = 0;

/*============================================================================
 * 公开接口实现
 *============================================================================*/

bool med_item_db_init(void)
{
    ESP_LOGI(TAG, "初始化医疗耗材数据库...");

    /* 将数据库复制到 PSRAM (加速查询) */
    size_t db_size = sizeof(MED_ITEM_DB);
    s_item_index_psram = (med_item_db_entry_t *)heap_caps_malloc(db_size, MALLOC_CAP_SPIRAM);

    if (!s_item_index_psram) {
        ESP_LOGE(TAG, "PSRAM 分配失败! (需要 %u bytes)", db_size);
        return false;
    }

    memcpy(s_item_index_psram, MED_ITEM_DB, db_size);
    s_total_items = ITEM_DB_COUNT;

    ESP_LOGI(TAG, "数据库初始化完成:");
    ESP_LOGI(TAG, "  - 总条目数: %d", s_total_items);
    ESP_LOGI(TAG, "  - PSRAM占用: %u KB", db_size / 1024);
    ESP_LOGI(TAG, "  - 一号柜: 酒精/开塞露/皮肤抑菌粉");
    ESP_LOGI(TAG, "  - 二号柜: 碘伏/双氧水");
    ESP_LOGI(TAG, "  - 三号柜: 生理盐水/棉签/一次性手套");

    return true;
}

bool med_item_db_find(const char *query, med_item_query_result_t *result, int min_score)
{
    if (!query || !result || !s_item_index_psram) return false;

    int best_score = 0;
    const med_item_db_entry_t *best_match = NULL;

    /* 遍历所有耗材, 计算相似度 */
    for (int i = 0; i < s_total_items; i++) {
        const med_item_db_entry_t *item = &s_item_index_psram[i];

        /* 1. 与中文名匹配 */
        int score_cn = med_similarity_score(query, item->name_cn);

        /* 2. 与拼音匹配 */
        int score_pinyin = med_similarity_score(query, item->name_pinyin);

        /* 3. 与别名匹配 (支持部分匹配，用 | 分隔) */
        int score_alias = 0;
        if (item->alias) {
            /* 分割别名 (用 | 分隔) */
            char alias_buf[256];
            strncpy(alias_buf, item->alias, sizeof(alias_buf) - 1);
            alias_buf[sizeof(alias_buf) - 1] = '\0';

            char *token = strtok(alias_buf, "|");
            while (token) {
                int score = med_similarity_score(query, token);
                if (score > score_alias) {
                    score_alias = score;
                }
                token = strtok(NULL, "|");
            }
        }

        /* ★ 4. 子串匹配加分 (如果查询词是拼音或别名的子串，给高分) */
        int substring_bonus = 0;
        if (strstr(item->name_pinyin, query) != NULL) {
            substring_bonus = 95;  /* 拼音子串完美匹配 */
        } else if (item->alias && strstr(item->alias, query) != NULL) {
            substring_bonus = 90;  /* 别名子串匹配 */
        }

        /* 取最高分 */
        int max_score = score_cn;
        if (score_pinyin > max_score) max_score = score_pinyin;
        if (score_alias > max_score) max_score = score_alias;
        if (substring_bonus > max_score) max_score = substring_bonus;

        if (max_score > best_score) {
            best_score = max_score;
            best_match = item;
        }
    }

    /* 检查是否达到阈值 */
    if (best_score >= min_score && best_match) {
        result->item_id     = best_match->item_id;
        result->name_cn     = best_match->name_cn;
        result->cabinet_num = best_match->cabinet_num;
        result->row         = best_match->row;
        result->col         = best_match->col;
        result->match_score = best_score;

        ESP_LOGI(TAG, "查询成功: \"%s\" → %s (柜号=%d, 分数=%d)",
                 query, best_match->name_cn, best_match->cabinet_num, best_score);
        return true;
    }

    ESP_LOGD(TAG, "未找到匹配: \"%s\" (最高分=%d, 阈值=%d)", query, best_score, min_score);
    return false;
}

const med_item_db_entry_t* med_item_db_get_by_id(uint16_t item_id)
{
    if (!s_item_index_psram) return NULL;

    for (int i = 0; i < s_total_items; i++) {
        if (s_item_index_psram[i].item_id == item_id) {
            return &s_item_index_psram[i];
        }
    }
    return NULL;
}

void med_item_db_get_stats(int *total_items, size_t *psram_usage)
{
    if (total_items) *total_items = s_total_items;
    if (psram_usage) *psram_usage = sizeof(MED_ITEM_DB);
}
