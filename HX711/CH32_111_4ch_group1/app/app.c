#include "app.h"
#include "app_mqtt.h"
#include "app_scheduler.h"
#include "eth_driver.h"
#include "wchnet.h"   // 必须加！定义了WCHNETTIMERPERIOD等所有宏
#include "hx711.h"
#include "uart_cmd.h"
#include "sht31.h"
#include "esp32_protocol.h"
#include "rfid_r2000.h"
#include "stdio.h"
#include "string.h"
#include "stdlib.h"

/* 授权卡号列表（你可以自己填写）*/
typedef struct {
    uint8_t card_id[4];
    uint16_t user_id;
    const char *name;
    uint8_t auth_level;  /* 权限等级: 0=无权限, 1=普通, 2=管制 */
} authorized_card_t;

/* 授权卡号数据库 */
static const authorized_card_t authorized_cards[] = {
    /* 示例卡号，请替换为你的实际卡号 */
    /* 格式: {{卡号4字节}, 工号, "姓名", 权限等级} */
    {{0x00, 0x00, 0x00, 0x00}, 1001, "张伟", 2},  // 管制权限
    {{0x00, 0x00, 0x00, 0x00}, 1002, "李芳", 2},  // 管制权限
    {{0xC1, 0x14, 0xAE, 0x0A}, 1003, "王磊", 1},  // 普通权限
    {{0x00, 0x00, 0x00, 0x00}, 1004, "刘洋", 1},  // 普通权限
    {{}, 1005, "陈静", 2},  // 管制权限（示例实际卡号）
    /* 添加更多授权卡号... */
};

#define AUTHORIZED_CARDS_COUNT (sizeof(authorized_cards) / sizeof(authorized_cards[0]))

/* 鉴权状态 */
static volatile bool waiting_for_auth = false;  /* 是否正在等待刷卡鉴权 */
static volatile uint8_t required_auth_level = 0;  /* 所需权限等级 */

/**
 * @brief  检查卡号是否授权并验证权限等级
 * @param  card_id: 4字节卡号
 * @param  user_id: 输出用户ID
 * @param  name: 输出用户名
 * @param  auth_level: 输出权限等级
 * @return true: 授权, false: 未授权
 */
static bool check_card_authorization(const uint8_t *card_id, uint16_t *user_id, const char **name, uint8_t *auth_level)
{
    for(uint8_t i = 0; i < AUTHORIZED_CARDS_COUNT; i++)
    {
        if(memcmp(card_id, authorized_cards[i].card_id, 4) == 0)
        {
            if(user_id) *user_id = authorized_cards[i].user_id;
            if(name) *name = authorized_cards[i].name;
            if(auth_level) *auth_level = authorized_cards[i].auth_level;
            return true;
        }
    }
    return false;
}

/**
 * @brief  RFID卡号读取回调函数
 * @param  card_id: 4字节卡号
 */
static void rfid_card_callback(const uint8_t *card_id)
{
    uint16_t user_id;
    const char *name;
    uint8_t user_auth_level;

    printf("[app] RFID card detected: %02X %02X %02X %02X\r\n",
           card_id[0], card_id[1], card_id[2], card_id[3]);

    /* 如果不在等待鉴权状态，忽略刷卡 */
    if(!waiting_for_auth)
    {
        printf("[app] 未在鉴权状态，忽略刷卡\r\n");
        return;
    }

    /* 检查卡号是否在授权列表中 */
    if(!check_card_authorization(card_id, &user_id, &name, &user_auth_level))
    {
        printf("[app] 鉴权失败: 未授权卡号\r\n");
        esp32_protocol_send_auth_result(0xFFFF, 0);  // 0=失败
        waiting_for_auth = false;
        return;
    }

    /* 检查权限等级是否满足要求 */
    if(user_auth_level < required_auth_level)
    {
        printf("[app] 鉴权失败: %s (ID=%u) 权限不足 (需要等级%d, 实际等级%d)\r\n",
               name, user_id, required_auth_level, user_auth_level);
        esp32_protocol_send_auth_result(user_id, 0);  // 0=失败
        waiting_for_auth = false;
        return;
    }

    /* 鉴权通过 */
    printf("[app] 鉴权通过: %s (ID=%u, 权限等级=%d)\r\n", name, user_id, user_auth_level);
    esp32_protocol_send_auth_result(user_id, 1);  // 1=通过
    waiting_for_auth = false;
}

static void app_usart_init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure = {0};
    USART_InitTypeDef USART_InitStructure = {0};

    /* 使用USART3：PB10(TX), PB11(RX) */
    /* 使能GPIOB和USART3时钟 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART3, ENABLE);

    /* USART3 TX (PB10) 配置为复用推挽输出 */
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_10;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOB, &GPIO_InitStructure);

    /* USART3 RX (PB11) 配置为浮空输入 */
    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_11;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOB, &GPIO_InitStructure);

    /* USART3配置：115200 8N1 */
    USART_InitStructure.USART_BaudRate = 115200;
    USART_InitStructure.USART_WordLength = USART_WordLength_8b;
    USART_InitStructure.USART_StopBits = USART_StopBits_1;
    USART_InitStructure.USART_Parity = USART_Parity_No;
    USART_InitStructure.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    USART_InitStructure.USART_Mode = USART_Mode_Tx | USART_Mode_Rx;
    USART_Init(USART3, &USART_InitStructure);

    /* 使能USART3接收中断 */
    USART_ITConfig(USART3, USART_IT_RXNE, ENABLE);
    NVIC_EnableIRQ(USART3_IRQn);

    /* 使能USART3 */
    USART_Cmd(USART3, ENABLE);

    printf("\r\n=== HX711 Debug Console (USART3: PB10/PB11) ===\r\n");
    printf("Type 'help' for command list\r\n");
    printf("> ");
}

static void app_tick_timer_init(void)
{
    TIM_TimeBaseInitTypeDef tim_base_init = {0};
    RCC_ClocksTypeDef RCC_Clocks;

    /* 获取实际的时钟频率 */
    RCC_GetClocksFreq(&RCC_Clocks);

    /* TIM2用于网络协议栈，每10ms触发 */
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2, ENABLE);
    tim_base_init.TIM_Period = SystemCoreClock / 1000000;
    tim_base_init.TIM_Prescaler = WCHNETTIMERPERIOD * 1000 - 1;
    tim_base_init.TIM_ClockDivision = 0;
    tim_base_init.TIM_CounterMode = TIM_CounterMode_Up;
    TIM_TimeBaseInit(TIM2, &tim_base_init);
    TIM_ITConfig(TIM2, TIM_IT_Update, ENABLE);
    TIM_Cmd(TIM2, ENABLE);
    TIM_ClearITPendingBit(TIM2, TIM_IT_Update);
    NVIC_EnableIRQ(TIM2_IRQn);

    /* TIM3用于调度器时基，每1ms触发 */
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3, ENABLE);

    /* 配置为1ms周期：使用合理的预分频和周期值 */
    /* 96MHz / 96 = 1MHz, 1MHz / 1000 = 1kHz = 1ms */
    tim_base_init.TIM_Prescaler = 96 - 1;      // 预分频到1MHz
    tim_base_init.TIM_Period = 1000 - 1;       // 计数1000次 = 1ms
    tim_base_init.TIM_ClockDivision = 0;
    tim_base_init.TIM_CounterMode = TIM_CounterMode_Up;
    TIM_TimeBaseInit(TIM3, &tim_base_init);
    TIM_ITConfig(TIM3, TIM_IT_Update, ENABLE);
    TIM_Cmd(TIM3, ENABLE);
    TIM_ClearITPendingBit(TIM3, TIM_IT_Update);
    NVIC_EnableIRQ(TIM3_IRQn);

    /* 使能以太网中断 */
    NVIC_EnableIRQ(ETH_IRQn);

//    printf("[timer] TIM3 Clock: %lu Hz, Prescaler: %d, Period: %d\r\n",
//           tim3_clock, tim_base_init.TIM_Prescaler + 1, tim_base_init.TIM_Period + 1);
}

/* MQTT消息接收回调函数 */
static void mqtt_message_callback(const char *topic, const uint8_t *payload, uint32_t len)
{
    printf("[app] MQTT message received:\r\n");
    printf("  Topic: %s\r\n", topic);
    printf("  Payload: ");

    char cmd_buf[128] = {0};
    if(len < sizeof(cmd_buf))
    {
        memcpy(cmd_buf, payload, len);
        cmd_buf[len] = '\0';

        for(uint32_t i = 0; i < len; i++)
        {
            printf("%c", payload[i]);
        }
        printf("\r\n");

        /* 解析MQTT命令 */
        if(strcmp(cmd_buf, "tare") == 0)
        {
            HX711_Tare();
            printf("[MQTT] Tare completed\r\n");
        }
        else if(strncmp(cmd_buf, "cal ", 4) == 0)
        {
            /* 手动解析整数 */
            int weight_int = 0;
            const char *p = cmd_buf + 4;
            while(*p >= '0' && *p <= '9')
            {
                weight_int = weight_int * 10 + (*p - '0');
                p++;
            }
            float weight = (float)weight_int;

            if(weight > 0)
            {
                HX711_Calibrate(weight);
                printf("[MQTT] Calibration completed with %.2f g\r\n", weight);
            }
        }
        else if(strcmp(cmd_buf, "read") == 0)
        {
            uint32_t ad = HX711_GetFilteredValue();
            int32_t delta = ad - HX711_GetOffset();
            float weight_val = (float)delta / HX711_GetScale();
            if(weight_val < 0) weight_val = 0;

            int32_t w_int = (int32_t)weight_val;
            int32_t w_frac = (int32_t)((weight_val - w_int) * 100);
            if(w_frac < 0) w_frac = -w_frac;

            char response[64];
            snprintf(response, sizeof(response), "AD=%lu,Weight=%ld.%02ld g", ad, w_int, w_frac);
            app_mqtt_publish(MQTT_PUB_TOPIC, response);
        }
    }
}

/* ESP32协议消息接收回调函数 */
static void esp32_message_callback(uint8_t cmd, const uint8_t *data, uint8_t len)
{
    printf("[app] ESP32 CMD received: cmd=0x%02X, len=%d\r\n", cmd, len);

    switch(cmd)
    {
        case ESP32_CMD_OPEN_CABINET:
            if(len >= 1)
            {
                uint8_t cabinet_num = data[0];
                printf("[ESP32] 打开柜门请求: 柜号=0x%02X\r\n", cabinet_num);

                /* 根据柜号设置所需权限等级 */
                if(cabinet_num == 0x03)  /* 3号柜：管制耗材 */
                {
                    required_auth_level = 2;  /* 需要管制权限 */
                    printf("[ESP32] 3号柜（管制耗材），需要权限等级2\r\n");
                }
                else  /* 其他柜：普通耗材 */
                {
                    required_auth_level = 1;  /* 需要普通权限 */
                    printf("[ESP32] 普通柜，需要权限等级1\r\n");
                }

                /* 进入等待鉴权状态 */
                waiting_for_auth = true;
                printf("[ESP32] 等待刷卡鉴权...\r\n");

                /* TODO: 实现柜门控制逻辑（开锁等） */
            }
            break;

        case ESP32_CMD_QUERY_WEIGHT:
            printf("[ESP32] 查询重量\r\n");
            /* 读取HX711重量数据 */
            {
                uint32_t ad = HX711_GetFilteredValue();
                int32_t delta = ad - HX711_GetOffset();
                float weight_val = (float)delta / HX711_GetScale();
                if(weight_val < 0) weight_val = 0;

                /* 转换为克 */
                uint16_t weight_g = (uint16_t)weight_val;

                /* 发送重量回传 */
                esp32_protocol_send_weight(weight_g);
                printf("[ESP32] 重量回传: %u g\r\n", weight_g);
            }
            break;

        case ESP32_CMD_QUERY_ENV:
            printf("[ESP32] 查询环境数据\r\n");
            /* 读取温湿度 */
            {
                float temperature = 0, humidity = 0;
                SHT31_ReadData(&temperature, &humidity);

                /* 发送环境数据回传 */
                esp32_protocol_send_env(temperature, humidity);
                printf("[ESP32] 环境回传: T=%.1f°C, H=%.1f%%\r\n", temperature, humidity);
            }
            break;

        case ESP32_CMD_QUERY_REMAIN:
            printf("[ESP32] 查询耗材余量\r\n");
            /* TODO: 实现余量查询逻辑 */
            {
                uint16_t remain = 100;  /* 示例值 */
                esp32_protocol_send_remain(remain);
                printf("[ESP32] 余量回传: %u\r\n", remain);
            }
            break;

        case ESP32_CMD_LOCK_ALL:
            if(len >= 1 && data[0] == 0xFF)
            {
                printf("[ESP32] 全柜锁定\r\n");
                /* TODO: 实现全柜锁定逻辑 */
            }
            break;

        default:
            printf("[ESP32] 未知命令: 0x%02X\r\n", cmd);
            break;
    }
}

void app_init(void)
{
    app_usart_init();
    uart_cmd_init();
    app_tick_timer_init();

    /* 初始化HX711称重模块 */
    HX711_Init();

    /* 初始化SHT31温湿度传感器 */
    SHT31_Init();

    /* 初始化RFID读写器 */
    RFID_Init();
    NVIC_EnableIRQ(UART4_IRQn);  /* 使能UART4中断 */
    RFID_RegisterCallback(rfid_card_callback);

    /* 初始化ESP32协议 */
    esp32_protocol_init();
    esp32_protocol_register_callback(esp32_message_callback);

    /* 初始化MQTT应用层 */
    app_mqtt_init();

    /* 注册MQTT消息回调 */
    app_mqtt_register_callback(mqtt_message_callback);

    /* 最后初始化调度器，确保tick基准正确 */
    app_scheduler_init();

    printf("[app] Application initialized\r\n");
    printf("[app] ESP32 protocol ready on USART3\r\n");
    printf("[app] RFID reader ready on UART4\r\n");
}

void app_run(void)
{
    /* 处理串口命令 */
    uart_cmd_process();

    /* 运行任务调度器 */
    app_scheduler_run();
}
