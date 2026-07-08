#ifndef __APP_TASKS_H
#define __APP_TASKS_H

#include "debug.h"

void app_task_heartbeat(void);
void app_task_hx711_state_machine(void);
void app_task_telemetry(void);
void app_task_mqtt_process(void);

#endif
