#ifndef MED_SEMANTIC_H
#define MED_SEMANTIC_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

/*============================================================================
 * Med-Vortex 语义查询引擎
 *
 * 功能:
 *  - Levenshtein 编辑距离相似度算法 (模糊匹配)
 *  - 关键词触发识别 ("哪里", "位置", "查询", "怎么用")
 *  - 耗材品名智能检索 (支持拼音 + 中文)
 *  - 大规模数据存储在 PSRAM (1000+ 条)
 *============================================================================*/

/* ---- Levenshtein 编辑距离 ---- */

/**
 * @brief 计算两个字符串的 Levenshtein 编辑距离
 * @param s1 字符串1
 * @param s2 字符串2
 * @return 编辑距离 (越小越相似, 0=完全相同)
 */
int med_levenshtein_distance(const char *s1, const char *s2);

/**
 * @brief 计算相似度百分比 (基于编辑距离)
 * @param s1 字符串1
 * @param s2 字符串2
 * @return 相似度 0-100 (100=完全相同)
 */
int med_similarity_score(const char *s1, const char *s2);

/* ---- 关键词触发检测 ---- */

/**
 * @brief 检测文本中是否包含位置查询关键词
 * @param text 用户输入文本
 * @return true=包含位置查询意图
 */
bool med_is_location_query(const char *text);

/**
 * @brief 检测文本中是否包含操作指导关键词
 * @param text 用户输入文本
 * @return true=包含操作指导意图
 */
bool med_is_howto_query(const char *text);

/**
 * @brief 提取文本中的耗材品名 (去除关键词)
 * @param text 用户输入 (如 "纱布在哪里")
 * @param item_name 输出耗材名 (如 "纱布")
 * @param max_len item_name 缓冲区大小
 * @return true=成功提取
 */
bool med_extract_item_name(const char *text, char *item_name, size_t max_len);

#ifdef __cplusplus
}
#endif

#endif /* MED_SEMANTIC_H */
