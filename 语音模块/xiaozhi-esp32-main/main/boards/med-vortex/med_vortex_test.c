#include "med_vortex_test.h"
#include "med_vortex_task.h"
#include "med_vortex_uart.h"
#include "med_vortex_oled.h"
#include "med_vortex_tts.h"
#include "voice_dict.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <esp_log.h>
#include <esp_system.h>
#include <esp_heap_caps.h>
#include <driver/uart.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#define TAG "MedTest"

/*============================================================================
 * 串口测试模块实现
 *
 * 复用 MED_UART (GPIO17/18), 读取文本命令并分发到对应子系统。
 * 测试模式下 UART 同时用于:
 *   - 接收用户文本命令 (输入)
 *   - 输出测试结果和提示 (输出)
 *============================================================================*/

/* 串口输出辅助 */
static void test_print(const char *msg)
{
    uart_write_bytes(MED_UART_PORT_NUM, msg, strlen(msg));
    uart_write_bytes(MED_UART_PORT_NUM, "\r\n", 2);
}

static void test_printf(const char *fmt, ...)
{
    char buf[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    uart_write_bytes(MED_UART_PORT_NUM, buf, strlen(buf));
    uart_write_bytes(MED_UART_PORT_NUM, "\r\n", 2);
}

/* ---- 帮助信息 ---- */
static void cmd_help(void)
{
    test_print("=== Med-Vortex 串口测试 ===");
    test_print("ASR模拟:");
    test_print("  open1        打开一号柜门");
    test_print("  open2        打开二号柜门");
    test_print("  open3        打开三号柜门(管制)");
    test_print("  lock         操作完成锁门");
    test_print("  weight       查询重量");
    test_print("  stock        查询余量");
    test_print("  env          查询温湿度");
    test_print("  reboot       重启");
    test_print("");
    test_print("模拟CH32回传:");
    test_print("  auth OK 1001     鉴权通过");
    test_print("  auth FAIL 1002   鉴权失败");
    test_print("  rfid             RFID异常(仅3号柜)");
    test_print("  warn             余量预警");
    test_print("  w 1500           重量=1500g");
    test_print("  temp 256 650     温度25.6 湿度65.0");
    test_print("  remain 42        余量=42");
    test_print("  locate 1 3       耗材1在3号柜");
    test_print("");
    test_print("调试:");
    test_print("  tts 105          数字转中文");
    test_print("  oled standby/listen/auth/alarm/info");
    test_print("  heap             内存信息");
    test_print("  state            系统状态");
    test_print("  dict <id>        查耗材字典");
    test_print("  user <id>        查用户字典");
    test_print("===========================");
}

/* ---- 模拟 UART 帧回调 (伪造 CH32 回传帧) ---- */
/* 声明 med_vortex_task.c 中的 ASR 回调 */
extern void med_vortex_on_asr_result(int cmd_id);

/**
 * 构造并注入一个虚拟 UART 帧, 直接调用 UART 回调
 * 这样整个业务链条都能跑通
 */
static void inject_uart_frame(uint8_t cmd, const uint8_t *data, uint8_t data_len)
{
    /* 构造帧: 55 AA [cmd] [data...] [xor] BB, 通过 UART 发给自己 */
    uint8_t buf[MED_UART_MAX_PAYLOAD + 5];
    uint8_t idx = 0;
    buf[idx++] = 0x55;
    buf[idx++] = 0xAA;
    buf[idx++] = cmd;
    uint8_t xor_val = cmd;
    for (uint8_t i = 0; i < data_len; i++) {
        buf[idx++] = data[i];
        xor_val ^= data[i];
    }
    buf[idx++] = xor_val;
    buf[idx++] = 0xBB;

    /* 写入 UART TX, 因为 TX/RX 是分开的无法回环,
     * 所以直接用 med_uart_send_frame 不行。
     * 改为直接构造 frame 结构并调用回调 */
    med_uart_frame_t frame;
    frame.cmd = cmd;
    frame.data_len = data_len;
    memcpy(frame.data, data, data_len);
    frame.valid = true;

    /* 通过已注册的回调注入 */
    test_printf("[TX] 注入帧 CMD=0x%02X LEN=%d", cmd, data_len);

    /* 直接触发事件 — 调用 med_vortex_task 中的 UART 帧处理 */
    extern void med_vortex_on_uart_frame_inject(const med_uart_frame_t *frame);
    med_vortex_on_uart_frame_inject(&frame);
}

/* ---- 命令处理 ---- */
static void process_command(char *cmd_line)
{
    /* 去掉尾部换行 */
    size_t len = strlen(cmd_line);
    while (len > 0 && (cmd_line[len-1] == '\n' || cmd_line[len-1] == '\r')) {
        cmd_line[--len] = '\0';
    }
    if (len == 0) return;

    ESP_LOGI(TAG, "收到命令: [%s]", cmd_line);

    /* ---- ASR 模拟命令 ---- */
    if (strcmp(cmd_line, "help") == 0 || strcmp(cmd_line, "?") == 0) {
        cmd_help();
    }
    else if (strcmp(cmd_line, "open1") == 0) {
        test_print("[ASR] 模拟: 打开一号柜门");
        med_vortex_on_asr_result(0);
    }
    else if (strcmp(cmd_line, "open2") == 0) {
        test_print("[ASR] 模拟: 打开二号柜门");
        med_vortex_on_asr_result(1);
    }
    else if (strcmp(cmd_line, "open3") == 0) {
        test_print("[ASR] 模拟: 打开三号柜门(管制)");
        med_vortex_on_asr_result(2);
    }
    else if (strcmp(cmd_line, "lock") == 0) {
        test_print("[ASR] 模拟: 操作完成锁门");
        med_vortex_on_asr_result(3);
    }
    else if (strcmp(cmd_line, "weight") == 0) {
        test_print("[ASR] 模拟: 查询实时重量");
        med_vortex_on_asr_result(4);
    }
    else if (strcmp(cmd_line, "stock") == 0) {
        test_print("[ASR] 模拟: 查询耗材余量");
        med_vortex_on_asr_result(5);
    }
    else if (strcmp(cmd_line, "env") == 0) {
        test_print("[ASR] 模拟: 查询环境数值");
        med_vortex_on_asr_result(6);
    }
    else if (strcmp(cmd_line, "reboot") == 0) {
        test_print("[ASR] 模拟: 重启");
        med_vortex_on_asr_result(7);
    }

    /* ---- 模拟 CH32 回传帧 ---- */
    else if (strncmp(cmd_line, "auth ", 5) == 0) {
        /* auth OK 1001  或  auth FAIL 1002 */
        char mode[8] = {0};
        int uid = 0;
        if (sscanf(cmd_line + 5, "%7s %d", mode, &uid) >= 2) {
            uint8_t auth_id = (strcmp(mode, "OK") == 0) ? 1 : 0;
            uint8_t data[3];
            data[0] = (uid >> 8) & 0xFF;
            data[1] = uid & 0xFF;
            data[2] = auth_id;
            test_printf("[CH32] 模拟鉴权: user=%d auth=%s", uid, mode);
            inject_uart_frame(0x62, data, 3);
        } else {
            test_print("用法: auth OK 1001  或  auth FAIL 1002");
        }
    }
    else if (strcmp(cmd_line, "rfid") == 0) {
        test_print("[CH32] 模拟: RFID管制品异常");
        uint8_t data[] = {0x01};
        inject_uart_frame(0x65, data, 1);
    }
    else if (strcmp(cmd_line, "warn") == 0) {
        test_print("[CH32] 模拟: 余量预警 0x51");
        uint8_t data[] = {0x01};
        inject_uart_frame(0x51, data, 1);
    }
    else if (cmd_line[0] == 'w' && cmd_line[1] == ' ') {
        /* w 1500 → 重量回传 */
        int grams = atoi(cmd_line + 2);
        uint8_t data[2];
        data[0] = (grams >> 8) & 0xFF;
        data[1] = grams & 0xFF;
        test_printf("[CH32] 模拟重量回传: %d 克", grams);
        inject_uart_frame(0xB1, data, 2);
    }
    else if (strncmp(cmd_line, "temp ", 5) == 0) {
        /* temp 256 650 → 25.6℃ 65.0% */
        int t = 0, h = 0;
        if (sscanf(cmd_line + 5, "%d %d", &t, &h) == 2) {
            uint8_t data[4];
            data[0] = (t >> 8) & 0xFF;
            data[1] = t & 0xFF;
            data[2] = (h >> 8) & 0xFF;
            data[3] = h & 0xFF;
            test_printf("[CH32] 模拟温湿度: T=%.1f H=%.1f", t/10.0f, h/10.0f);
            inject_uart_frame(0xB2, data, 4);
        } else {
            test_print("用法: temp 256 650 (温度x10 湿度x10)");
        }
    }
    else if (strncmp(cmd_line, "remain ", 7) == 0) {
        int r = atoi(cmd_line + 7);
        uint8_t data[2];
        data[0] = (r >> 8) & 0xFF;
        data[1] = r & 0xFF;
        test_printf("[CH32] 模拟余量回传: %d", r);
        inject_uart_frame(0xB4, data, 2);
    }
    else if (strncmp(cmd_line, "locate ", 7) == 0) {
        int item_id = 0, cab = 0;
        if (sscanf(cmd_line + 7, "%d %d", &item_id, &cab) == 2) {
            uint8_t data[3];
            data[0] = (item_id >> 8) & 0xFF;
            data[1] = item_id & 0xFF;
            data[2] = cab;
            test_printf("[CH32] 模拟位置回传: item=%d 柜号=%d", item_id, cab);
            inject_uart_frame(0xB0, data, 3);
        } else {
            test_print("用法: locate 1 3 (耗材ID 柜号)");
        }
    }

    /* ---- 调试命令 ---- */
    else if (strncmp(cmd_line, "tts ", 4) == 0) {
        float val = atof(cmd_line + 4);
        bool is_float = (strchr(cmd_line + 4, '.') != NULL);
        char *result = med_vortex_num_to_cn(val, is_float);
        test_printf("[TTS] %.1f → %s", val, result);
    }
    else if (strncmp(cmd_line, "oled ", 5) == 0) {
        const char *mode_str = cmd_line + 5;
        if (strcmp(mode_str, "standby") == 0) {
            med_oled_set_mode(MED_OLED_STANDBY);
            test_print("[OLED] → STANDBY");
        } else if (strcmp(mode_str, "listen") == 0) {
            med_oled_set_mode(MED_OLED_LISTENING);
            test_print("[OLED] → LISTENING");
        } else if (strcmp(mode_str, "auth") == 0) {
            med_oled_set_mode(MED_OLED_AUTH);
            med_oled_set_text("测试用户", "鉴权中...");
            test_print("[OLED] → AUTH");
        } else if (strcmp(mode_str, "alarm") == 0) {
            med_oled_set_alarm("测试告警");
            test_print("[OLED] → ALARM (1Hz闪烁)");
        } else if (strcmp(mode_str, "info") == 0) {
            med_oled_set_mode(MED_OLED_INFO);
            med_oled_set_text("测试信息", "一切正常");
            test_print("[OLED] → INFO");
        } else {
            test_print("用法: oled standby/listen/auth/alarm/info");
        }
    }
    else if (strcmp(cmd_line, "heap") == 0) {
        med_vortex_print_heap_info();
        size_t ifree = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        size_t pfree = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        test_printf("[HEAP] 内部=%uKB  PSRAM=%uKB", ifree/1024, pfree/1024);
    }
    else if (strcmp(cmd_line, "state") == 0) {
        const char *state_names[] = {
            "IDLE", "LISTENING", "WAIT_AUTH", "WAIT_AUTH_65",
            "WAIT_REPLY", "SPEAKING", "ALARM"
        };
        int st = (int)med_vortex_get_state();
        const char *name = (st >= 0 && st < 7) ? state_names[st] : "UNKNOWN";
        test_printf("[STATE] %d = %s  cabinet=0x%02X", st, name, current_op_cabinet);
    }
    else if (strncmp(cmd_line, "dict ", 5) == 0) {
        int id = atoi(cmd_line + 5);
        const med_item_entry_t *item = med_item_lookup((uint16_t)id);
        if (item) {
            test_printf("[DICT] ID=%d 名称=%s 管制=%d", item->item_id, item->name, item->is_controlled);
        } else {
            test_printf("[DICT] ID=%d 未找到", id);
        }
    }
    else if (strncmp(cmd_line, "user ", 5) == 0) {
        int id = atoi(cmd_line + 5);
        const med_user_entry_t *user = med_user_lookup((uint16_t)id);
        if (user) {
            test_printf("[USER] ID=%d 姓名=%s 权限=%d", user->user_id, user->name, user->auth_level);
        } else {
            test_printf("[USER] ID=%d 未找到", id);
        }
    }
    else if (strcmp(cmd_line, "reset") == 0) {
        med_vortex_reset_to_idle();
        test_print("[RESET] 已复位到待机状态");
    }
    else {
        test_printf("未知命令: %s (输入 help 查看帮助)", cmd_line);
    }
}

/* ---- 串口读取任务 ---- */
static void test_uart_task(void *arg)
{
    char line_buf[128];
    int  line_pos = 0;
    uint8_t byte;

    test_print("");
    test_print("=== Med-Vortex 串口测试就绪 ===");
    test_print("输入 help 查看所有命令");
    test_print(">");

    while (1) {
        int len = uart_read_bytes(MED_UART_PORT_NUM, &byte, 1, pdMS_TO_TICKS(100));
        if (len <= 0) continue;

        /* 回显 */
        uart_write_bytes(MED_UART_PORT_NUM, &byte, 1);

        if (byte == '\n' || byte == '\r') {
            if (line_pos > 0) {
                line_buf[line_pos] = '\0';
                uart_write_bytes(MED_UART_PORT_NUM, "\r\n", 2);
                process_command(line_buf);
                line_pos = 0;
                test_print(">");
            }
        } else if (byte == 0x08 || byte == 0x7F) {
            /* 退格 */
            if (line_pos > 0) {
                line_pos--;
                uart_write_bytes(MED_UART_PORT_NUM, "\b \b", 3);
            }
        } else {
            if (line_pos < (int)sizeof(line_buf) - 1) {
                line_buf[line_pos++] = (char)byte;
            }
        }
    }
}

void med_test_init(void)
{
    ESP_LOGI(TAG, "串口测试模块初始化 (UART%d TX=%d RX=%d)",
             MED_UART_PORT_NUM, MED_UART_TX_PIN, MED_UART_RX_PIN);

    /* UART 已在 med_uart_init() 中初始化, 这里直接创建读取任务 */
    /* 注意: 测试模式下, UART 同时被 test_uart_task 和 med_uart_rx_task 读取
     * 为避免冲突, 测试模式下 med_uart_init() 不应同时运行。
     * 解决: 测试模块自己初始化 UART, 不调用 med_uart_init() */

    /* 检查 UART 是否已初始化, 如果没有则初始化 */
    uart_config_t uart_cfg = {
        .baud_rate  = MED_UART_BAUD_RATE,
        .data_bits  = UART_DATA_8_BITS,
        .parity     = UART_PARITY_DISABLE,
        .stop_bits  = UART_STOP_BITS_1,
        .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_param_config(MED_UART_PORT_NUM, &uart_cfg));
    ESP_ERROR_CHECK(uart_set_pin(MED_UART_PORT_NUM,
                                 MED_UART_TX_PIN, MED_UART_RX_PIN,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_driver_install(MED_UART_PORT_NUM,
                                        MED_UART_BUF_SIZE * 2,
                                        MED_UART_BUF_SIZE,
                                        0, NULL, 0));

    xTaskCreatePinnedToCore(test_uart_task, "med_test_uart",
                            4096, NULL, 5, NULL, 0);

    ESP_LOGI(TAG, "串口测试就绪, 请用终端连接 GPIO%d(TX)/GPIO%d(RX)",
             MED_UART_TX_PIN, MED_UART_RX_PIN);
}
