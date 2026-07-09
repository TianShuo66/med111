#ifndef MED_FAQ_H
#define MED_FAQ_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*============================================================================
 * Med-Vortex 医疗问答知识库
 *
 * 功能:
 *  - 预存储常见医疗SPD操作问答 (存储在 Flash, ~5KB)
 *  - 简单关键词匹配 (模拟 NLP 意图识别)
 *  - 支持模糊查询和多关键词
 *============================================================================*/

/* 问答条目 */
typedef struct {
    const char *keywords;       /* 关键词列表 (空格分隔), 如 "开柜 打开 柜门" */
    const char *answer;         /* 回答文本 (中文) */
    uint8_t     priority;       /* 优先级 (越高越优先匹配) */
} med_faq_entry_t;

/**
 * @brief 初始化问答库
 */
void med_faq_init(void);

/**
 * @brief 查询问答库
 * @param question 用户问题 (中文拼音或中文文本)
 * @return 匹配的回答文本, 未找到返回 NULL
 */
const char* med_faq_query(const char *question);

/**
 * @brief 关键词匹配得分 (调试用)
 * @param question 用户问题
 * @param faq_index 问答库索引
 * @return 匹配分数 (0-100)
 */
int med_faq_match_score(const char *question, int faq_index);

#ifdef __cplusplus
}
#endif

#endif /* MED_FAQ_H */
