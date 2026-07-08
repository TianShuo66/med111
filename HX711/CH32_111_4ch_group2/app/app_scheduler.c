#include "app_scheduler.h"
#include "app_tasks.h"

static volatile uint32_t s_app_tick_ms = 0;
static uint8_t s_task_num = 0;

static app_task_t scheduler_task[] =
{
    {app_task_mqtt_process, 10, 0},     /* MQTT网络处理，10ms周期 */
    {app_task_heartbeat, 10, 0},        /* 心跳任务，10ms周期 */
    {app_task_hx711_state_machine, 1, 0}, /* HX711状态机，1ms周期 */
    {app_task_telemetry, 500, 0},       /* 遥测任务，5000ms周期 */
};

void app_scheduler_init(void)
{
    uint8_t i;
    s_task_num = (uint8_t)(sizeof(scheduler_task) / sizeof(scheduler_task[0]));

    /* 初始化所有任务的last_run为当前时间 */
    uint32_t now = app_scheduler_get_tick();
    for(i = 0; i < s_task_num; i++)
    {
        scheduler_task[i].last_run = now;
    }
}

void app_scheduler_run(void)
{
    uint8_t i;
    uint32_t now_time = app_scheduler_get_tick();

    for(i = 0; i < s_task_num; i++)
    {
        uint32_t elapsed = now_time - scheduler_task[i].last_run;
        if(elapsed >= scheduler_task[i].period_ms)
        {
            /* 更新为期望的下次执行时间，避免误差累积 */
            scheduler_task[i].last_run += scheduler_task[i].period_ms;
            scheduler_task[i].task_func();
        }
    }
}

uint32_t app_scheduler_get_tick(void)
{
    return s_app_tick_ms;
}

void app_scheduler_tick_inc(void)
{
    s_app_tick_ms++;
}
