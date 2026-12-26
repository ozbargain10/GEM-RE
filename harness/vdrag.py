#!/usr/bin/env python3
"""Drag helper for the Nikon Scan VNC session.

Usage: vdrag.py x1 y1 x2 y2 [steps]
"""
import sys
import time

from vncdotool import api


def main():
    x1, y1, x2, y2 = (int(v) for v in sys.argv[1:5])
    steps = int(sys.argv[5]) if len(sys.argv) > 5 else 12
    client = api.connect('127.0.0.1::5900')
    client.mouseMove(x1, y1)
    time.sleep(0.3)
    client.mouseDown(1)
    time.sleep(0.3)
    for i in range(1, steps + 1):
        x = x1 + (x2 - x1) * i // steps
        y = y1 + (y2 - y1) * i // steps
        client.mouseMove(x, y)
        time.sleep(0.08)
    time.sleep(0.3)
    client.mouseUp(1)
    time.sleep(0.5)
    client.disconnect()


if __name__ == '__main__':
    main()
