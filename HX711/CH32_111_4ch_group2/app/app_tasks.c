#include "app_tasks.h"
#include "app_scheduler.h"
#include "app_mqtt.h"
#include "hx711.h"
#include "sht31.h"

/* 全局变量存储温湿度数据 */
static float g_temperature = 0.0f;
static float g_humidity = 0.0f;
static uint8_t g_sht31_valid = 0;

void app_task_heartbeat(void)
{
    /* 预留给LED心跳、按键扫描等高频轻任务 */
}

void app_task_hx711_state_machine(void)
{
    /* HX711状态机任务，1ms周期调用 */
    HX711_StateMachine();
}

void app_task_telemetry(void)
{
    printf("[app] tick=%lu ms\r\n", app_scheduler_get_tick());

    /* 读取SHT31温湿度数据 */
    /* 暂时注释掉，等硬件连接后再启用 */

    if(SHT31_ReadData(&g_temperature, &g_humidity))
    {
        g_sht31_valid = 1;

        int32_t temp_int = (int32_t)g_temperature;
        int32_t temp_frac = (int32_t)((g_temperature - temp_int) * 100);
        if(temp_frac < 0) temp_frac = -temp_frac;

        int32_t humi_int = (int32_t)g_humidity;
        int32_t humi_frac = (int32_t)((g_humidity - humi_int) * 100);
        if(humi_frac < 0) humi_frac = -humi_frac;

        printf("[SHT31] Temperature: %ld.%02ld C, Humidity: %ld.%02ld %%\r\n",
               temp_int, temp_frac, humi_int, humi_frac);
    }
    else
    {
        g_sht31_valid = 0;
        printf("[SHT31] Read failed\r\n");
    }


    /* 检查是否有滤波数据（至少采集过一次） */
    if(HX711_IsDataReady())
    {
        uint32_t weight_ad = HX711_GetFilteredValue();

        /* 计算重量 - 使用运行时的offset和scale */
        int32_t delta = weight_ad - HX711_GetOffset();
        float weight_g = (float)delta / HX711_GetScale();
        if(weight_g < 0) weight_g = 0;

        /* 将浮点数转换为整数部分和小数部分来打印 */
        int32_t weight_int = (int32_t)weight_g;
        int32_t weight_frac = (int32_t)((weight_g - weight_int) * 100);
        if(weight_frac < 0) weight_frac = -weight_frac;

        printf("[HX711] AD Value: %lu, Weight: %ld.%02ld g\r\n",
               weight_ad, weight_int, weight_frac);

        /* 如果MQTT已连接，发布遥测数据（包含温湿度） */
        if(app_mqtt_is_connected())
        {
            char msg[128];
            if(g_sht31_valid)
            {
                int32_t temp_int = (int32_t)g_temperature;
                int32_t temp_frac = (int32_t)((g_temperature - temp_int) * 100);
                if(temp_frac < 0) temp_frac = -temp_frac;

                int32_t humi_int = (int32_t)g_humidity;
                int32_t humi_frac = (int32_t)((g_humidity - humi_int) * 100);
                if(humi_frac < 0) humi_frac = -humi_frac;

                snprintf(msg, sizeof(msg),
                         "tick=%lu,ad=%lu,weight=%ld.%02ld,temp=%ld.%02ld,humi=%ld.%02ld",
                         app_scheduler_get_tick(), weight_ad, weight_int, weight_frac,
                         temp_int, temp_frac, humi_int, humi_frac);
            }
            else
            {
                snprintf(msg, sizeof(msg), "tick=%lu,ad=%lu,weight=%ld.%02ld",
                         app_scheduler_get_tick(), weight_ad, weight_int, weight_frac);
            }
            app_mqtt_publish(MQTT_PUB_TOPIC, msg);
        }

        /* 清除标志，等待下次新数据 */
        HX711_ClearDataReadyFlag();
    }
    else
    {
        printf("[HX711] Waiting for data...\r\n");
    }
}

void app_task_mqtt_process(void)
{
    /* MQTT网络处理任务 */
    app_mqtt_process();
}
