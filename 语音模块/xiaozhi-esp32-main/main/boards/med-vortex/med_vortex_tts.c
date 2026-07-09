#include "med_vortex_tts.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <esp_heap_caps.h>
#include <esp_log.h>

#define TAG "MedTTS"

/*============================================================================
 * 医疗级 TTS 数字→中文转换引擎实现
 * 返回指针指向 PSRAM 静态 Buffer，无内存碎片
 *============================================================================*/

/* 中文数字常量 */
static const char *cn_digits_ling[] = {
    "零", "一", "二", "三", "四", "五", "六", "七", "八", "九"
};
static const char *cn_digits_dong[] = {
    "洞", "一", "二", "三", "四", "五", "六", "七", "八", "九"
};

static const char *cn_units[] = { "", "十", "百", "千" };

/* PSRAM 静态缓冲区 */
static char *s_tts_buf = NULL;
static bool  s_use_dong = false;

void med_tts_init(void)
{
    if (s_tts_buf == NULL) {
        s_tts_buf = (char *)heap_caps_calloc(1, MED_TTS_BUF_SIZE, MALLOC_CAP_SPIRAM);
        if (s_tts_buf == NULL) {
            ESP_LOGE(TAG, "无法在PSRAM分配TTS缓冲区, 回退内部RAM");
            s_tts_buf = (char *)calloc(1, MED_TTS_BUF_SIZE);
        }
    }
}

void med_tts_set_zero_mode(bool use_dong)
{
    s_use_dong = use_dong;
}

/* 获取当前 "0" 的读法 */
static inline const char* get_zero(void)
{
    return s_use_dong ? cn_digits_dong[0] : cn_digits_ling[0];
}

/* 获取数字读法 */
static inline const char* get_digit(int d)
{
    if (d < 0 || d > 9) return "";
    return s_use_dong ? cn_digits_dong[d] : cn_digits_ling[d];
}

/**
 * @brief 将 0~9999 的整数转为中文, 追加到 buf
 *        示例: 105→一百零五, 150→一百五十, 10→十, 1000→一千
 */
static void int_to_cn_4digits(int n, char *buf, size_t bufsize)
{
    if (n == 0) {
        strncat(buf, get_zero(), bufsize - strlen(buf) - 1);
        return;
    }

    int digits[4];
    digits[3] = n / 1000;          /* 千位 */
    digits[2] = (n / 100) % 10;    /* 百位 */
    digits[1] = (n / 10) % 10;     /* 十位 */
    digits[0] = n % 10;            /* 个位 */

    bool prev_zero = false;     /* 上一位是否为0, 用于插入"零" */
    bool started   = false;     /* 是否已开始输出非零位 */

    for (int i = 3; i >= 0; i--) {
        if (digits[i] == 0) {
            if (started) prev_zero = true;
            continue;
        }
        /* 需要插入"零" */
        if (prev_zero) {
            strncat(buf, get_zero(), bufsize - strlen(buf) - 1);
        }
        /* 特殊: "十几"省略前面的"一" */
        if (i == 1 && digits[i] == 1 && !started) {
            strncat(buf, cn_units[i], bufsize - strlen(buf) - 1);
        } else {
            strncat(buf, get_digit(digits[i]), bufsize - strlen(buf) - 1);
            strncat(buf, cn_units[i], bufsize - strlen(buf) - 1);
        }
        prev_zero = false;
        started = true;
    }
}

char* med_vortex_num_to_cn(float val, bool is_float)
{
    if (s_tts_buf == NULL) {
        med_tts_init();
    }
    memset(s_tts_buf, 0, MED_TTS_BUF_SIZE);

    /* 处理负数 */
    if (val < 0) {
        strncat(s_tts_buf, "负", MED_TTS_BUF_SIZE - 1);
        val = -val;
    }

    int integer_part = (int)val;
    int wan  = integer_part / 10000;     /* 万位 */
    int rest = integer_part % 10000;     /* 万以下 */

    if (wan > 0) {
        int_to_cn_4digits(wan, s_tts_buf, MED_TTS_BUF_SIZE);
        strncat(s_tts_buf, "万", MED_TTS_BUF_SIZE - strlen(s_tts_buf) - 1);
        if (rest > 0 && rest < 1000) {
            /* 万后不足四位, 加"零" */
            strncat(s_tts_buf, get_zero(), MED_TTS_BUF_SIZE - strlen(s_tts_buf) - 1);
        }
    }

    if (rest > 0 || wan == 0) {
        if (wan > 0 && rest >= 1000) {
            /* 万后有千位, 不用补零 */
        }
        int_to_cn_4digits(rest, s_tts_buf, MED_TTS_BUF_SIZE);
    }

    /* 处理小数部分 */
    if (is_float) {
        /* 取一位小数 */
        float frac = val - (float)integer_part;
        int decimal_digit = (int)(frac * 10.0f + 0.5f) % 10;
        if (decimal_digit > 0 || is_float) {
            strncat(s_tts_buf, "点", MED_TTS_BUF_SIZE - strlen(s_tts_buf) - 1);
            strncat(s_tts_buf, get_digit(decimal_digit),
                    MED_TTS_BUF_SIZE - strlen(s_tts_buf) - 1);
        }
    }

    return s_tts_buf;
}
