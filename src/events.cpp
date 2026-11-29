#include "events.h"

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

namespace {
QueueHandle_t evQ = nullptr;
QueueHandle_t cmdQ = nullptr;
}  // namespace

void eventsBegin() {
  evQ = xQueueCreate(16, sizeof(Ev));
  cmdQ = xQueueCreate(8, sizeof(Cmd));
  configASSERT(evQ && cmdQ);
}

void postEvent(const Ev &e) { xQueueSend(evQ, &e, 0); }
bool nextEvent(Ev &e) { return xQueueReceive(evQ, &e, 0) == pdTRUE; }
bool postCmd(const Cmd &c) { return xQueueSend(cmdQ, &c, 0) == pdTRUE; }
bool postCmd(CmdType type) {
  Cmd c{};
  c.type = type;
  return postCmd(c);
}
bool nextCmd(Cmd &c) { return xQueueReceive(cmdQ, &c, 0) == pdTRUE; }
