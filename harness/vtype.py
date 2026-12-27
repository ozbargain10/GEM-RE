#!/usr/bin/env python3
"""Type text into a VNC session with correct shift handling.

Usage:
  vtype.py 127.0.0.1::5900 type "some text" ...   (one or more actions)
  vtype.py 127.0.0.1::5900 type "dir d:\\" key enter capture out.png

Actions:
  type <text>       send text (with proper shift for : " \\ etc)
  key <name>        send a single key (enter, esc, tab, super-r, shift-;, ...)
  pause <seconds>   wait
  capture <file>    save a screenshot
  click <x> <y>     move and left-click
  dclick <x> <y>    double click
"""
import sys
import time
from vncdotool import api

SHIFTED = {
    '!': '1', '@': '2', '#': '3', '$': '4', '%': '5', '^': '6', '&': '7',
    '*': '8', '(': '9', ')': '0', '_': '-', '+': '=', '{': '[', '}': ']',
    '|': '\\', ':': ';', '"': "'", '<': ',', '>': '.', '?': '/', '~': '`',
}


def send_text(client, text):
    for ch in text:
        if ch == ' ':
            client.keyPress('space')
        elif ch.isalpha() and ch.isupper():
            client.keyPress('shift-' + ch.lower())
        elif ch in SHIFTED:
            b = SHIFTED[ch]
            if b == '-':
                client.keyPress('shift-minus')
            elif b == '\\':
                client.keyPress('shift-bslash')
            else:
                client.keyPress('shift-' + b)
        elif ch == ' ':
            client.keyPress('space')
        elif ch == '\\':
            client.keyPress('bslash')
        else:
            client.keyPress(ch)


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        sys.exit(1)
    server = sys.argv[1]
    client = api.connect(server)
    args = sys.argv[2:]
    i = 0
    while i < len(args):
        a = args[i]
        if a == 'type':
            send_text(client, args[i + 1]); i += 2
        elif a == 'key':
            client.keyPress(args[i + 1]); i += 2
        elif a == 'pause':
            time.sleep(float(args[i + 1])); i += 2
        elif a == 'capture':
            client.captureScreen(args[i + 1]); i += 2
        elif a == 'hold':
            client.mouseMove(int(args[i + 1]), int(args[i + 2]))
            client.mouseDown(1); time.sleep(float(args[i + 3])); client.mouseUp(1); i += 4
        elif a == 'drag':
            x1, y1, x2, y2 = (int(args[i + 1]), int(args[i + 2]), int(args[i + 3]), int(args[i + 4]))
            client.mouseMove(x1, y1); client.mouseDown(1); client.mouseMove(x2, y2); client.mouseUp(1); i += 5
        elif a == 'wheel':
            # wheel <x> <y> <count> <up|down>
            import time as _t
            x=int(args[i+1]); y=int(args[i+2]); n=int(args[i+3]); d=args[i+4]
            button = 4 if d=='up' else 5
            client.mouseMove(x, y)
            for _ in range(n):
                client.mousePress(button); _t.sleep(0.05)
            i += 5
        elif a == 'move':
            client.mouseMove(int(args[i + 1]), int(args[i + 2])); i += 3
        elif a == 'click':
            client.mouseMove(int(args[i + 1]), int(args[i + 2]))
            client.mousePress(1); i += 3
        elif a == 'dclick':
            client.mouseMove(int(args[i + 1]), int(args[i + 2]))
            client.mousePress(1); time.sleep(0.05); client.mousePress(1); i += 3
        else:
            print('unknown action', a); sys.exit(2)
    time.sleep(0.3)
    client.disconnect()
    api.shutdown()


if __name__ == '__main__':
    main()
