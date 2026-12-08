#pragma once

#include "config.h"

#ifdef ARDUINO
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

void netTimeInit(SemaphoreHandle_t stateMutex,
                 QueueHandle_t netCmdQueue,
                 QueueHandle_t ctrlCmdQueue,
                 NetworkState* sharedNetState);

void netTimeTask(void* pvParameters);
#endif
