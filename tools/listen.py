"""Listens to the Mouse MIDI adapter on a computer and checks what it sends.

    uv run --with python-rtmidi python listen.py [seconds]

Prints event counts, gaps in the sequence numbers, the motion rate, and the records of a firmware
built with -DADAPTER_DEBUG=ON (its log is asked for by sending the adapter a note).
"""
import sys
import time

import rtmidi

seconds = float(sys.argv[1]) if len(sys.argv) > 1 else 10
midi_in, midi_out = rtmidi.MidiIn(), rtmidi.MidiOut()
port = next((i for i, name in enumerate(midi_in.get_ports()) if "Mouse MIDI" in name), None)
if port is None:
    sys.exit("adapter not found")
midi_in.ignore_types(sysex=False)
midi_in.open_port(port)
out = next((i for i, name in enumerate(midi_out.get_ports()) if "Mouse MIDI" in name), None)
if out is not None:
    midi_out.open_port(out)
    time.sleep(0.3)
    midi_out.send_message([0x90, 0, 1])

counts = {0: 0, 1: 0, 2: 0}
lost = other = debug = 0
last = None
total = [0, 0]
times, buttons = [], []
start = time.time()
while time.time() - start < seconds:
    message = midi_in.get_message()
    if not message:
        time.sleep(0.0005)
        continue
    data = message[0]
    if data[:4] == [0xF0, 0x7D, 0x48, 0x4D] and len(data) == 11 and data[5] in counts:
        seq, kind = data[4], data[5]
        if last is not None:
            lost += (seq - last - 1) % 128
        last = seq
        a = (data[6] | data[7] << 7) - 8192
        b = (data[8] | data[9] << 7) - 8192
        counts[kind] += 1
        if kind == 0:
            total[0] += a
            total[1] += b
            times.append(time.perf_counter())
        elif kind == 1:
            buttons.append((data[6], "down" if data[7] else "up"))
    elif data[:4] == [0xF0, 0x7D, 0x48, 0x44]:
        debug += 1
        body = data[5:-1]
        record = bytes(body[i] << 4 | body[i + 1] for i in range(0, len(body) - 1, 2))
        print(f"{time.time() - start:6.2f} {chr(data[4])} {record.hex(' ')}")
    elif data[:4] == [0xF0, 0x7D, 0x48, 0x43]:
        debug += 1
    else:
        other += 1

print(f"motion={counts[0]} button={counts[1]} scroll={counts[2]} lost={lost} other={other} debug={debug} moved={tuple(total)}")
gaps = sorted(b - a for a, b in zip(times, times[1:]) if b - a < 0.05)
if gaps:
    print(f"motion gap ms: median {gaps[len(gaps) // 2] * 1000:.2f}, p99 {gaps[int(len(gaps) * 0.99)] * 1000:.2f}")
print("buttons:", buttons[:30])
