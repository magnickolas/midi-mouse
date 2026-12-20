#include "mouse_hid.h"

#include <string.h>

// ---- report descriptor ------------------------------------------------------------------------

#define MAX_USAGES 16
#define MAX_IDS 8

typedef struct {
  uint16_t usage_page;
  uint16_t report_count; // a vendor report can run past 255 fields
  uint8_t report_size, report_id;
} globals_t;

static mouse_layout_t *layout_for(mouse_iface_t *mouse, uint8_t report_id) {
  for (uint8_t i = 0; i < mouse->layouts; i++) {
    if (mouse->layout[i].report_id == report_id) return &mouse->layout[i];
  }
  if (mouse->layouts == MOUSE_MAX_LAYOUTS) return NULL;
  mouse_layout_t *layout = &mouse->layout[mouse->layouts++];
  memset(layout, 0, sizeof *layout);
  layout->report_id = report_id;
  return layout;
}

bool mouse_parse(mouse_iface_t *mouse, const uint8_t *d, size_t length) {
  memset(mouse, 0, sizeof *mouse);
  globals_t g = {0}, stack[4];
  uint8_t depth = 0;
  uint32_t usage[MAX_USAGES], usage_min = 0, usage_max = 0;
  uint8_t usages = 0;
  bool range = false;
  // Input reports are laid out per report ID.
  uint8_t ids[MAX_IDS], id_count = 0;
  uint16_t bits[MAX_IDS];

  size_t i = 0;
  while (i < length) {
    uint8_t prefix = d[i++];
    if (prefix == 0xFE) { // a long item: skip it
      if (i + 2 > length) break;
      i += 2u + d[i];
      continue;
    }
    uint8_t size = prefix & 3;
    if (size == 3) size = 4;
    if (i + size > length) break;
    uint32_t value = 0;
    for (uint8_t b = 0; b < size; b++) value |= (uint32_t)d[i + b] << (8 * b);
    i += size;

    uint8_t type = (prefix >> 2) & 3, tag = prefix >> 4;
    if (type == 1) { // global
      switch (tag) {
        case 0: g.usage_page = (uint16_t)value; break;
        case 7: g.report_size = (uint8_t)value; break;
        case 8: g.report_id = (uint8_t)value; mouse->report_ids = true; break;
        case 9: g.report_count = (uint16_t)value; break;
        case 10: if (depth < 4) stack[depth++] = g; break;
        case 11: if (depth) g = stack[--depth]; break;
        default: break;
      }
    } else if (type == 2) { // local
      // A 4-byte usage names its page too.
      if (size < 4) value |= (uint32_t)g.usage_page << 16;
      if (tag == 0 && usages < MAX_USAGES) usage[usages++] = value;
      if (tag == 1) { usage_min = value; range = true; }
      if (tag == 2) { usage_max = value; range = true; }
    } else if (type == 0) { // main
      if (tag == 8) { // Input
        uint8_t slot = 0;
        while (slot < id_count && ids[slot] != g.report_id) slot++;
        if (slot == id_count) {
          if (id_count == MAX_IDS) return false;
          ids[id_count] = g.report_id;
          bits[id_count++] = 0;
        }
        bool constant = value & 1, variable = value & 2, relative = value & 4;
        for (uint16_t n = 0; n < g.report_count && !constant && variable; n++) {
          uint32_t u;
          if (n < usages) u = usage[n];
          else if (range) u = usage_min + (uint32_t)(n - usages) > usage_max ? usage_max : usage_min + (uint32_t)(n - usages);
          else if (usages) u = usage[usages - 1];
          else break;
          uint16_t page = (uint16_t)(u >> 16), id = (uint16_t)u;
          mouse_field_t field = {(uint16_t)(bits[slot] + n * g.report_size), g.report_size};
          bool axis = page == 0x01 && relative && (id == 0x30 || id == 0x31 || id == 0x38);
          bool pan = page == 0x0C && id == 0x238;
          bool button = page == 0x09 && id >= 1 && id <= MOUSE_MAX_BUTTONS && g.report_size == 1;
          if (!(axis || pan || button) || field.size == 0 || field.size > 32) continue;
          mouse_layout_t *layout = layout_for(mouse, g.report_id);
          if (!layout) continue;
          if (axis && id == 0x30) layout->x = field;
          if (axis && id == 0x31) layout->y = field;
          if (axis && id == 0x38) layout->wheel = field;
          if (pan) layout->pan = field;
          if (button) {
            layout->button[id - 1] = field.offset;
            layout->buttons |= (uint8_t)(1u << (id - 1));
          }
        }
        bits[slot] = (uint16_t)(bits[slot] + g.report_size * g.report_count);
      }
      usages = 0;
      range = false;
    }
  }

  // Keep only the reports a mouse moves with.
  uint8_t kept = 0;
  for (uint8_t n = 0; n < mouse->layouts; n++) {
    if (mouse->layout[n].x.size && mouse->layout[n].y.size) mouse->layout[kept++] = mouse->layout[n];
  }
  mouse->layouts = kept;
  return kept != 0;
}

void mouse_boot(mouse_iface_t *mouse) {
  memset(mouse, 0, sizeof *mouse);
  mouse_layout_t *layout = &mouse->layout[0];
  mouse->layouts = 1;
  layout->buttons = 7;
  layout->button[0] = 0;
  layout->button[1] = 1;
  layout->button[2] = 2;
  layout->x = (mouse_field_t){8, 8};
  layout->y = (mouse_field_t){16, 8};
  // Absent from a 3-byte boot report: read as 0.
  layout->wheel = (mouse_field_t){24, 8};
}

// ---- reports ----------------------------------------------------------------------------------

static int32_t field(const uint8_t *report, size_t length, mouse_field_t f) {
  if (!f.size || (size_t)f.offset + f.size > length * 8) return 0;
  uint32_t value = 0;
  for (uint8_t b = 0; b < f.size; b++) {
    uint16_t bit = (uint16_t)(f.offset + b);
    value |= (uint32_t)((report[bit >> 3] >> (bit & 7)) & 1) << b;
  }
  if (f.size < 32 && (value >> (f.size - 1))) value |= ~0u << f.size;
  return (int32_t)value;
}

static int16_t take(int32_t *left) {
  int32_t step = *left > MOUSE_VALUE_MAX ? MOUSE_VALUE_MAX : *left < MOUSE_VALUE_MIN ? MOUSE_VALUE_MIN : *left;
  *left -= step;
  return (int16_t)step;
}

size_t mouse_decode(mouse_iface_t *mouse, const uint8_t *report, size_t length, mouse_event_t *out) {
  const mouse_layout_t *layout = NULL;
  if (mouse->report_ids) {
    if (!length) return 0;
    for (uint8_t n = 0; n < mouse->layouts; n++) {
      if (mouse->layout[n].report_id == report[0]) layout = &mouse->layout[n];
    }
    report++;
    length--;
  } else if (mouse->layouts) {
    layout = &mouse->layout[0];
  }
  if (!layout) return 0;

  size_t count = 0;
  int32_t dx = field(report, length, layout->x), dy = field(report, length, layout->y);
  // A move too far for one message goes out as several.
  while ((dx || dy) && count < MOUSE_MAX_EVENTS - MOUSE_MAX_BUTTONS - 1) {
    int16_t a = take(&dx), b = take(&dy);
    out[count++] = (mouse_event_t){MOUSE_MOTION, a, b};
  }

  uint8_t down = 0;
  for (uint8_t n = 0; n < MOUSE_MAX_BUTTONS; n++) {
    if ((layout->buttons >> n & 1) && field(report, length, (mouse_field_t){layout->button[n], 1})) {
      down |= (uint8_t)(1u << n);
    }
  }
  // Only this report's buttons can change with it.
  uint8_t changed = (uint8_t)((down ^ mouse->held) & layout->buttons);
  for (uint8_t n = 0; n < MOUSE_MAX_BUTTONS; n++) {
    if (changed >> n & 1) out[count++] = (mouse_event_t){MOUSE_BUTTON, n, (int16_t)(down >> n & 1)};
  }
  mouse->held = (uint8_t)(mouse->held ^ changed);

  int32_t wheel = field(report, length, layout->wheel), pan = field(report, length, layout->pan);
  if (wheel || pan) out[count++] = (mouse_event_t){MOUSE_SCROLL, take(&pan), take(&wheel)};
  return count;
}

size_t mouse_release(mouse_iface_t *mouse, mouse_event_t *out) {
  size_t count = 0;
  for (uint8_t n = 0; n < MOUSE_MAX_BUTTONS; n++) {
    if (mouse->held >> n & 1) out[count++] = (mouse_event_t){MOUSE_BUTTON, n, 0};
  }
  mouse->held = 0;
  return count;
}

// ---- MIDI -------------------------------------------------------------------------------------

void mouse_packets(const mouse_event_t *event, uint8_t seq, uint8_t out[16]) {
  uint8_t a_lo, a_hi, b_lo, b_hi;
  if (event->kind == MOUSE_BUTTON) {
    a_lo = (uint8_t)event->a;
    a_hi = (uint8_t)event->b;
    b_lo = b_hi = 0;
  } else {
    uint16_t a = (uint16_t)(event->a + 8192), b = (uint16_t)(event->b + 8192);
    a_lo = a & 0x7F;
    a_hi = (uint8_t)(a >> 7);
    b_lo = b & 0x7F;
    b_hi = (uint8_t)(b >> 7);
  }
  // 0x04: three bytes of a System Exclusive that goes on; 0x06: its last two.
  const uint8_t packets[16] = {
      0x04, 0xF0, 0x7D, 0x48, 0x04, 0x4D, seq & 0x7F, event->kind,
      0x04, a_lo, a_hi, b_lo, 0x06, b_hi, 0xF7,       0x00,
  };
  memcpy(out, packets, sizeof packets);
}
