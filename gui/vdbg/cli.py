"""
vdbg.cli - command-line access to the analyzer.
  python3 -m vdbg.cli PORT cmd "status" "halt" ...      runs commands, prints the replies
  python3 -m vdbg.cli PORT trace capture.vcd            reads the shown capture, writes a VCD
  python3 -m vdbg.cli PORT lcd screen.png               the LCD as it is now (mirror of the next frame)
  python3 -m vdbg.cli PORT events                       prints events and the DUT console until Ctrl+C
PORT: a serial port (/dev/ttyUSB1, COM5) or socket://localhost:5555 for tb_soc. --baud R switches the
link speed first (default 1000000; DIP SW1 on the board forces 115200).
SPDX-License-Identifier: MIT
"""
import argparse
import sys
import time

from .link import Link, write_vcd
from .model import SignalTable


def main(argv=None):
    ap = argparse.ArgumentParser(prog='vdbg.cli', description=__doc__.split('\n')[1])
    ap.add_argument('port')
    ap.add_argument('what', choices=['cmd', 'trace', 'lcd', 'events'])
    ap.add_argument('args', nargs='*')
    ap.add_argument('--baud', type=int, default=1000000)
    a = ap.parse_args(argv)
    lk = Link(a.port, baud=115200, timeout=30)
    try:
        if a.baud != 115200:
            lk.cmd(f'baud {a.baud}')
            time.sleep(0.05)
            if not a.port.startswith('socket://'):
                lk.ser.baudrate = a.baud
            lk.cmd('ping')
        if a.what == 'cmd':
            for c in a.args:
                print(f'> {c}\n{lk.cmd(c)}')
        elif a.what == 'trace':
            t = lk.read_trace()
            out = a.args[0] if a.args else 'capture.vcd'
            write_vcd(out, t, SignalTable().signals)
            print(f'{out}: {t.n} samples, groups {t.groups}, trigger at {t.trig}')
        elif a.what == 'lcd':
            from PIL import Image
            from .lcd import render, to_rgb888
            dl, gd, bg = lk.lcd()
            out = a.args[0] if a.args else 'lcd.png'
            Image.frombytes('RGB', (480, 272), to_rgb888(render(dl, gd, bg))).save(out)
            print(out)
        else:
            lk.on_event = lambda s: print('!', s, flush=True)
            lk.on_console = lambda b: sys.stdout.write(b.decode('latin-1').replace('\r', ''))
            while True:
                time.sleep(1)
    except KeyboardInterrupt:
        pass
    finally:
        lk.close()


if __name__ == '__main__':
    main()
