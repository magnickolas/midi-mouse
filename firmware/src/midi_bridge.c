#include "midi_bridge.h"

#define RING 256u
#define STALE_US 20000
#define PRUNE_INTERVAL_US 1000u

typedef struct {
  mouse_event_t event;
  uint32_t queued_at;
} queued_event_t;

// One writer and one reader. Each publishes its index after accessing the slots.
static queued_event_t ring[RING];
static uint32_t head, tail;

static queued_event_t held;
static bool holding, blocked, loss_pending;
static uint8_t packets[16], sent, seq, packet_seq;
static uint32_t blocked_at, last_pruned_at;

void midi_bridge_push(const mouse_event_t *events, size_t count, uint32_t now) {
  uint32_t write = __atomic_load_n(&head, __ATOMIC_RELAXED);
  for (size_t i = 0; i < count; i++) {
    while (write - __atomic_load_n(&tail, __ATOMIC_ACQUIRE) == RING) {}
    ring[write % RING] = (queued_event_t){events[i], now};
    __atomic_store_n(&head, ++write, __ATOMIC_RELEASE);
  }
}

static bool pop(queued_event_t *item) {
  uint32_t read = __atomic_load_n(&tail, __ATOMIC_RELAXED);
  if (read == __atomic_load_n(&head, __ATOMIC_ACQUIRE)) return false;
  *item = ring[read % RING];
  __atomic_store_n(&tail, read + 1, __ATOMIC_RELEASE);
  return true;
}

static bool stale(const queued_event_t *item, uint32_t now) {
  // The producer can enqueue a sample after the consumer reads the clock.
  return (int32_t)(now - item->queued_at) >= STALE_US;
}

static void prune_motion(uint32_t now) {
  if (holding && sent == 0 && held.event.kind == MOUSE_MOTION && stale(&held, now)) {
    holding = false;
    loss_pending = true;
  }

  uint32_t read = __atomic_load_n(&tail, __ATOMIC_RELAXED);
  uint32_t end = __atomic_load_n(&head, __ATOMIC_ACQUIRE);
  uint32_t keep = read;
  while (keep != end && stale(&ring[keep % RING], now)) keep++;

  // Move old button and wheel events to the end of the stale prefix, keeping order.
  // The producer cannot reuse a slot until the new tail is published.
  for (uint32_t at = keep; at != read;) {
    at--;
    if (ring[at % RING].event.kind != MOUSE_MOTION) {
      ring[--keep % RING] = ring[at % RING];
    }
  }
  if (keep != read) {
    loss_pending = true;
    __atomic_store_n(&tail, keep, __ATOMIC_RELEASE);
  }
}

static void merge_motion(mouse_event_t *event) {
  uint32_t read = __atomic_load_n(&tail, __ATOMIC_RELAXED);
  uint32_t end = __atomic_load_n(&head, __ATOMIC_ACQUIRE);
  for (; read != end; read++) {
    const mouse_event_t *next = &ring[read % RING].event;
    int32_t a = event->a + next->a, b = event->b + next->b;
    if (next->kind != MOUSE_MOTION || a > MOUSE_VALUE_MAX || a < MOUSE_VALUE_MIN ||
        b > MOUSE_VALUE_MAX || b < MOUSE_VALUE_MIN) break;
    event->a = (int16_t)a;
    event->b = (int16_t)b;
  }
  __atomic_store_n(&tail, read, __ATOMIC_RELEASE);
}

void midi_bridge_send(uint32_t now, bool (*write_packet)(const uint8_t packet[4])) {
  if (blocked && now - blocked_at >= STALE_US && now - last_pruned_at >= PRUNE_INTERVAL_US) {
    prune_motion(now);
    last_pruned_at = now;
  }

  bool coalesce = false;
  while (true) {
    if (!holding) {
      if (!pop(&held)) return;
      holding = true;
      if (coalesce && held.event.kind == MOUSE_MOTION) merge_motion(&held.event);
    }
    if (sent == 0) {
      packet_seq = (seq + loss_pending) & 0x7F;
      mouse_packets(&held.event, packet_seq, packets);
    }
    while (sent < 4 && write_packet(&packets[4 * sent])) {
      if (sent == 0) loss_pending = false;
      sent++;
    }
    if (sent != 4) {
      if (!blocked) blocked_at = last_pruned_at = now;
      blocked = true;
      return;
    }

    holding = false;
    sent = 0;
    seq = (packet_seq + 1) & 0x7F;
    if (blocked) {
      if (now - blocked_at >= STALE_US) prune_motion(now);
      coalesce = true;
      blocked = false;
    }
  }
}

bool midi_bridge_discard(void) {
  queued_event_t item;
  bool had_events = false;
  while (pop(&item)) had_events = true;
  holding = blocked = loss_pending = false;
  sent = 0;
  return had_events;
}
