#ifndef __APP_SCHEDULER_H
#define __APP_SCHEDULER_H

#include "debug.h"

typedef void (*app_task_func_t)(void);

typedef struct
{
    app_task_func_t task_func;
    uint32_t period_ms;
    uint32_t last_run;
} app_task_t;

void app_scheduler_init(void);
void app_scheduler_run(void);
uint32_t app_scheduler_get_tick(void);
void app_scheduler_tick_inc(void);

#endif
