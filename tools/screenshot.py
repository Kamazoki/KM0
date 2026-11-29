#!/usr/bin/env python3
"""Grab screenshots of every carousel page over serial.
   ~/.venvs/strava_dash/bin/python tools/screenshot.py /dev/cu.usbmodem101 out_dir [pages]"""
import sys, time, os, serial
from PIL import Image

port, out = sys.argv[1], sys.argv[2]
pages = int(sys.argv[3]) if len(sys.argv) > 3 else 4
os.makedirs(out, exist_ok=True)
s = serial.Serial(port, 115200, timeout=3)
time.sleep(0.5); s.reset_input_buffer()

def shot(name):
    s.write(b"S")
    while True:
        line = s.readline()
        if not line: raise SystemExit("no answer")
        if line.startswith(b"SHOT"):
            w, h = map(int, line.split()[1:3]); break
    raw = s.read(w * h * 2)
    img = Image.new("RGB", (w, h))
    px = img.load()
    for i in range(w * h):
        v = (raw[2 * i] << 8) | raw[2 * i + 1]
        px[i % w, i // w] = (((v >> 11) & 31) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31)
    img.resize((w * 2, h * 2), Image.NEAREST).save(os.path.join(out, name))
    print("saved", name)

for i in range(pages):
    time.sleep(0.6)
    shot(f"page{i}.png")
    s.write(b"N"); time.sleep(0.6)
