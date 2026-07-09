#include "med_semantic.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <esp_log.h>
#include <esp_heap_caps.h>

#define TAG "MedSemantic"

/*============================================================================
 * Levenshtein 编辑距离算法 (动态规划)
 *
 * 原理: 计算将 s1 转换为 s2 需要的最少操作次数 (插入/删除/替换)
 * 时间复杂度: O(m*n)
 * 空间优化: 使用滚动数组, 只需 O(min(m,n)) 空间
 *============================================================================*/

#define MIN3(a, b, c) ((a) < (b) ? ((a) < (c) ? (a) : (c)) : ((b) < (c) ? (b) : (c)))

int med_levenshtein_distance(const char *s1, const char *s2)
{
    if (!s1 || !s2) return -1;

    size_t len1 = strlen(s1);
    size_t len2 = strlen(s2);

    if (len1 == 0) return (int)len2;
    if (len2 == 0) return (int)len1;

    /* 优化: 让 len1 <= len2, 减少内存占用 */
    if (len1 > len2) {
        const char *temp = s1;
        s1 = s2;
        s2 = temp;
        size_t temp_len = len1;
        len1 = len2;
        len2 = temp_len;
    }

    /* 动态分配数组 (使用内部 SRAM, 因为需要频繁访问) */
    int *prev_row = (int *)malloc((len1 + 1) * sizeof(int));
    int *curr_row = (int *)malloc((len1 + 1) * sizeof(int));

    if (!prev_row || !curr_row) {
        free(prev_row);
        free(curr_row);
        ESP_LOGE(TAG, "Levenshtein 内存分配失败!");
        return -1;
    }

    /* 初始化第一行 */
    for (size_t i = 0; i <= len1; i++) {
        prev_row[i] = (int)i;
    }

    /* 动态规划填表 */
    for (size_t j = 1; j <= len2; j++) {
        curr_row[0] = (int)j;

        for (size_t i = 1; i <= len1; i++) {
            int cost = (tolower((unsigned char)s1[i - 1]) == tolower((unsigned char)s2[j - 1])) ? 0 : 1;

            curr_row[i] = MIN3(
                prev_row[i] + 1,      /* 删除 */
                curr_row[i - 1] + 1,  /* 插入 */
                prev_row[i - 1] + cost /* 替换 */
            );
        }

        /* 交换行 */
        int *temp = prev_row;
        prev_row = curr_row;
        curr_row = temp;
    }

    int distance = prev_row[len1];

    free(prev_row);
    free(curr_row);

    return distance;
}

int med_similarity_score(const char *s1, const char *s2)
{
    if (!s1 || !s2) return 0;

    int distance = med_levenshtein_distance(s1, s2);
    if (distance < 0) return 0;

    size_t max_len = strlen(s1);
    size_t len2 = strlen(s2);
    if (len2 > max_len) max_len = len2;

    if (max_len == 0) return 100;

    /* 相似度 = (1 - 编辑距离/最大长度) * 100 */
    int score = (int)(((float)(max_len - distance) / (float)max_len) * 100.0f);
    return (score < 0) ? 0 : (score > 100 ? 100 : score);
}

/*============================================================================
 * 关键词触发检测
 *============================================================================*/

/* 位置查询关键词库 (支持拼音和中文) */
static const char *LOCATION_KEYWORDS[] = {
    "zai na",       /* 在哪 */
    "na li",        /* 哪里 */
    "wei zhi",      /* 位置 */
    "cha xun",      /* 查询 */
    "zhao",         /* 找 */
    "fang zai",     /* 放在 */
    "cun fang",     /* 存放 */
    "在哪",
    "哪里",
    "位置",
    "查询",
    "找",
    NULL
};

/* 操作指导关键词库 */
static const char *HOWTO_KEYWORDS[] = {
    "zen me",       /* 怎么 */
    "ru he",        /* 如何 */
    "yong",         /* 用 */
    "cao zuo",      /* 操作 */
    "bang zhu",     /* 帮助 */
    "怎么",
    "如何",
    "操作",
    "帮助",
    NULL
};

static bool contains_any_keyword(const char *text, const char *keywords[])
{
    if (!text) return false;

    for (int i = 0; keywords[i] != NULL; i++) {
        if (strstr(text, keywords[i]) != NULL) {
            return true;
        }
    }
    return false;
}

bool med_is_location_query(const char *text)
{
    return contains_any_keyword(text, LOCATION_KEYWORDS);
}

bool med_is_howto_query(const char *text)
{
    return contains_any_keyword(text, HOWTO_KEYWORDS);
}

/*============================================================================
 * 耗材品名提取 (去除查询关键词)
 *============================================================================*/

bool med_extract_item_name(const char *text, char *item_name, size_t max_len)
{
    if (!text || !item_name || max_len == 0) return false;

    /* 复制原文本 */
    char *buffer = (char *)malloc(strlen(text) + 1);
    if (!buffer) return false;
    strcpy(buffer, text);

    /* 移除所有位置查询关键词 */
    for (int i = 0; LOCATION_KEYWORDS[i] != NULL; i++) {
        const char *kw = LOCATION_KEYWORDS[i];
        char *pos = strstr(buffer, kw);
        while (pos) {
            /* 用空格覆盖关键词 */
            memset(pos, ' ', strlen(kw));
            pos = strstr(buffer, kw);
        }
    }

    /* 去除前后空格 */
    char *start = buffer;
    while (*start && isspace((unsigned char)*start)) start++;

    char *end = start + strlen(start) - 1;
    while (end > start && isspace((unsigned char)*end)) end--;
    *(end + 1) = '\0';

    if (strlen(start) == 0) {
        free(buffer);
        return false;
    }

    strncpy(item_name, start, max_len - 1);
    item_name[max_len - 1] = '\0';

    free(buffer);
    return true;
}
