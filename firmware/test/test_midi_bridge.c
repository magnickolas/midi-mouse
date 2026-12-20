#include "midi_bridge.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t output[64];
static size_t written, available;

static bool write_packet(const uint8_t packet[4]) {
  if (!available) return false;
  assert(written + 4 <= sizeof output);
  memcpy(output + written, packet, 4);
  written += 4;
  available--;
  return true;
}

static void expect_event(size_t index, mouse_event_t event, uint8_t sequence) {
  uint8_t expected[16];
  mouse_packets(&event, sequence, expected);
  assert(memcmp(output + index * sizeof expected, expected, sizeof expected) == 0);
}

int main(void) {
  const mouse_event_t partial = {MOUSE_MOTION, 1, 0};
  const mouse_event_t release = {MOUSE_BUTTON, 0, 0};
  const mouse_event_t wheel = {MOUSE_SCROLL, 0, 1};

  midi_bridge_push(&partial, 1, 100);
  available = 1;
  midi_bridge_send(100, write_packet);
  assert(written == 4);

  const mouse_event_t backlog[] = {{MOUSE_MOTION, 40, 0}, release,
                                  {MOUSE_MOTION, 50, 0}, wheel};
  midi_bridge_push(backlog, sizeof backlog / sizeof *backlog, 200);
  midi_bridge_send(21000, write_packet);
  assert(written == 4);

  const mouse_event_t recent[] = {{MOUSE_MOTION, 4, 0}, {MOUSE_MOTION, 5, 0}};
  midi_bridge_push(recent, sizeof recent / sizeof *recent, 30000);
  available = sizeof output / 4 - 1;
  midi_bridge_send(30100, write_packet);
  assert(written == sizeof output);
  expect_event(0, partial, 0);
  expect_event(1, release, 2);
  expect_event(2, wheel, 3);
  expect_event(3, (mouse_event_t){MOUSE_MOTION, 9, 0}, 4);

  // With no packet in flight, an expired held event can be discarded too.
  // Cross the 32-bit timer boundary while the endpoint is blocked.
  written = available = 0;
  midi_bridge_push(&partial, 1, UINT32_MAX - 1000);
  midi_bridge_send(UINT32_MAX - 1000, write_packet);
  midi_bridge_push(&release, 1, 19500);
  available = 4;
  midi_bridge_send(20000, write_packet);
  assert(written == 16);
  expect_event(0, release, 6);

  puts("MIDI bridge stall recovery: ok");
}
