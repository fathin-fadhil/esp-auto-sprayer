#pragma once

#include "config.h"

#ifdef ARDUINO
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

void netTimeInit(SemaphoreHandle_t stateMutex,
                 QueueHandle_t netCmdQueue,
                 QueueHandle_t ctrlCmdQueue,
                 QueueHandle_t eventQueue,
                 QueueHandle_t ackQueue,
                 NetworkState* sharedNetState,
                 const TelemetrySnapshot* sharedTelemetry,
                 const SprayerConfig* sharedSprayerCfg,
                 uint32_t* sharedLocalChangeSeq);

void netTimeTask(void* pvParameters);
#endif
