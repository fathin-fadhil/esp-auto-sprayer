#include <cassert>
#include <cstdio>

#include "sensors.h"

static void testFloatDebounceRejectsSlosh() {
  DebouncedLevel flt;
  flt.init(true, 0);  // HIGH = water OK
  assert(!flt.isActive());

  // 200ms LOW spike (< 250ms debounce) must NOT trigger water low
  for (uint32_t t = 20; t <= 200; t += 20) {
    flt.update(false, t, FLOAT_DEBOUNCE_MS);
    assert(!flt.isActive());
  }
  // Returns HIGH
  flt.update(true, 220, FLOAT_DEBOUNCE_MS);
  assert(!flt.isActive());

  // Sustained LOW for 250ms DOES trigger water low
  flt.update(false, 1000, FLOAT_DEBOUNCE_MS);
  assert(!flt.isActive());
  flt.update(false, 1240, FLOAT_DEBOUNCE_MS);
  assert(!flt.isActive());
  bool changed = flt.update(false, 1250, FLOAT_DEBOUNCE_MS);
  assert(changed);
  assert(flt.isActive());
}

static void testButtonShortAndLongPresses() {
  ButtonTracker btn;
  btn.init(ButtonId::BOTTOM, true, 0);

  // Bounce < 50ms emits NONE
  ButtonEvent ev = btn.update(false, 10, false);
  assert(ev.type == ButtonEventType::NONE);
  ev = btn.update(true, 40, false);
  assert(ev.type == ButtonEventType::NONE);

  // Clean press at t=100, debounced at t=150, release at t=350 (debounced at t=400) -> SHORT_RELEASE
  assert(btn.update(false, 100, false).type == ButtonEventType::NONE);
  assert(btn.update(false, 150, false).type == ButtonEventType::NONE);  // press edge in non-repeat mode waits for release or long
  assert(btn.update(true, 350, false).type == ButtonEventType::NONE);
  ev = btn.update(true, 400, false);
  assert(ev.type == ButtonEventType::SHORT_RELEASE);
  assert(ev.id == ButtonId::BOTTOM);

  // Hold to 1050ms -> LONG_1S once, NO SHORT_RELEASE on release
  btn.update(false, 1000, false);
  btn.update(false, 1050, false);  // debounced press at 1050
  assert(btn.update(false, 2000, false).type == ButtonEventType::NONE);
  ev = btn.update(false, 2050, false);  // 1000ms held
  assert(ev.type == ButtonEventType::LONG_1S);
  assert(btn.update(false, 2100, false).type == ButtonEventType::NONE);  // only once
  btn.update(true, 2200, false);
  assert(btn.update(true, 2250, false).type == ButtonEventType::NONE);  // no short release!

  // Hold to 2050ms -> LONG_1S at 1000ms, LONG_2S at 2000ms, NONE on release
  btn.update(false, 3000, false);
  btn.update(false, 3050, false);  // debounced press at 3050
  assert(btn.update(false, 4050, false).type == ButtonEventType::LONG_1S);
  assert(btn.update(false, 5040, false).type == ButtonEventType::NONE);
  ev = btn.update(false, 5050, false);
  assert(ev.type == ButtonEventType::LONG_2S);
  assert(btn.update(false, 5200, false).type == ButtonEventType::NONE);
  btn.update(true, 5300, false);
  assert(btn.update(true, 5350, false).type == ButtonEventType::NONE);
}

static void testButtonRepeatAndAcceleration() {
  ButtonTracker btn;
  btn.init(ButtonId::TOP, true, 0);

  // Debounced press in repeatMode emits PRESS with stepMultiplier=1
  assert(btn.update(false, 100, true).type == ButtonEventType::NONE);
  ButtonEvent ev = btn.update(false, 150, true);
  assert(ev.type == ButtonEventType::PRESS);
  assert(ev.stepMultiplier == 1);

  // Before 500ms hold (150 + 500 = 650) -> NONE
  assert(btn.update(false, 640, true).type == ButtonEventType::NONE);

  // At 650ms -> HOLD_REPEAT x1
  ev = btn.update(false, 650, true);
  assert(ev.type == ButtonEventType::HOLD_REPEAT);
  assert(ev.stepMultiplier == 1);

  // At 800ms (+150ms) -> HOLD_REPEAT x1
  ev = btn.update(false, 800, true);
  assert(ev.type == ButtonEventType::HOLD_REPEAT);
  assert(ev.stepMultiplier == 1);

  // Must NEVER emit LONG_1S at 1150ms in repeatMode
  ev = btn.update(false, 1150, true);
  assert(ev.type == ButtonEventType::HOLD_REPEAT);
  assert(ev.stepMultiplier == 1);

  // At >= 2000ms hold (150 + 2000 = 2150) -> HOLD_REPEAT x10
  ev = btn.update(false, 2150, true);
  assert(ev.type == ButtonEventType::HOLD_REPEAT);
  assert(ev.stepMultiplier == 10);

  // Release emits NONE in repeatMode
  btn.update(true, 2300, true);
  assert(btn.update(true, 2350, true).type == ButtonEventType::NONE);
}

int main() {
  testFloatDebounceRejectsSlosh();
  testButtonShortAndLongPresses();
  testButtonRepeatAndAcceleration();
  printf("test_sensors: ALL PASSED\n");
  return 0;
}
