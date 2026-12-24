// Host stand-in for the FreeRTOS calls the buffer uses: a real mutex, so
// the tests can run threads against it.
#pragma once
#include <cstdint>
#include <mutex>

typedef std::mutex *SemaphoreHandle_t;
#define pdTRUE 1
#define portMAX_DELAY 0

inline SemaphoreHandle_t xSemaphoreCreateMutex() { return new std::mutex(); }
inline int xSemaphoreTake(SemaphoreHandle_t m, int)
{
  m->lock();
  return pdTRUE;
}
inline int xSemaphoreGive(SemaphoreHandle_t m)
{
  m->unlock();
  return pdTRUE;
}
inline void vSemaphoreDelete(SemaphoreHandle_t m) { delete m; }
