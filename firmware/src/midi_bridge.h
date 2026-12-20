#ifndef MIDI_BRIDGE_H
#define MIDI_BRIDGE_H

#include "mouse_hid.h"

// The USB host core produces events. The MIDI device core drains or discards them.
void midi_bridge_push(const mouse_event_t *events, size_t count, uint32_t now);
void midi_bridge_send(uint32_t now, bool (*write_packet)(const uint8_t packet[4]));
bool midi_bridge_discard(void);

#endif
