"""
vdbg.link - host side of the Verilog_Debugger USB link (BL702 UART bridge, or the simulator's TCP port).

Frames: COBS( channel, seq, payload..., crc16_lo, crc16_hi ) followed by 0x00; CRC-16/CCITT (poly 0x1021,
init 0xFFFF) over channel, seq and payload. The firmware starts in text mode and switches to frames at the
first 0x00 it receives; it falls back to text after 2 s without a valid frame (Link pings while idle).

Channels: 0 CMD (command / final reply part), 1 EVENT, 2 CONSOLE, 3 TRACE, 4 MEM, 5 LCD, 6 STREAM, 7 MORE
(earlier parts of a long reply).
SPDX-License-Identifier: MIT
"""
import queue
import struct
import threading
import time

import serial

CH_CMD, CH_EVENT, CH_CONS, CH_TRACE, CH_MEM, CH_LCD, CH_STREAM, CH_MORE = range(8)


def crc16(data, c=0xFFFF):
    for b in data:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
    return c


def cobs_encode(data):
    out = bytearray()
    i = 0
    n = len(data)
    while True:
        j = i
        while j < n and data[j] != 0 and j - i < 254:
            j += 1
        out.append(j - i + 1)
        out += data[i:j]
        if j - i == 254 and j < n:
            i = j
            continue
        if j >= n:
            break
        i = j + 1
    return bytes(out)


def cobs_decode(data):
    out = bytearray()
    i = 0
    n = len(data)
    while i < n:
        code = data[i]
        i += 1
        if code == 0:
            raise ValueError('zero in COBS data')
        out += data[i:i + code - 1]
        i += code - 1
        if code < 255 and i < n:
            out.append(0)
    return bytes(out)


def make_frame(ch, seq, payload=b''):
    raw = bytes([ch, seq & 0xFF]) + bytes(payload)
    c = crc16(raw)
    return b'\x00' + cobs_encode(raw + bytes([c & 0xFF, c >> 8])) + b'\x00'


class LinkError(Exception):
    pass


class Link:
    """Binary session with the analyzer. Thread-safe command calls; events, console bytes, LCD records and
    stream samples are delivered through callbacks (called from the reader thread) and queues."""

    def __init__(self, url, baud=115200, timeout=10.0):
        self.ser = serial.serial_for_url(url, baudrate=baud, timeout=0.05)
        self.timeout = timeout
        self.seq = 0
        self.lock = threading.Lock()
        self.replies = {}                       # seq -> queue of (channel, payload)
        self.events = queue.Queue()
        self.console = queue.Queue()
        self.stream = queue.Queue()
        self.on_event = None
        self.on_console = None
        self.on_lcd = None
        self.on_stream = None
        self.bad_frames = 0
        self.alive = True
        self.last_tx = 0.0
        self.rx_thread = threading.Thread(target=self._reader, daemon=True)
        self.rx_thread.start()
        self.ser.write(b'\r\x00')               # leave text mode
        self.ping_thread = threading.Thread(target=self._pinger, daemon=True)
        self.ping_thread.start()

    # ---------------- reader ----------------
    def _reader(self):
        buf = bytearray()
        while self.alive:
            try:
                d = self.ser.read(4096)
            except Exception:
                time.sleep(0.1)
                continue
            if not d:
                continue
            buf += d
            while True:
                k = buf.find(0)
                if k < 0:
                    break
                fr = bytes(buf[:k])
                del buf[:k + 1]
                if fr:
                    self._frame(fr)

    def _frame(self, enc):
        try:
            raw = cobs_decode(enc)
        except ValueError:
            self.bad_frames += 1
            return
        if len(raw) < 4 or crc16(raw[:-2]) != raw[-2] | (raw[-1] << 8):
            self.bad_frames += 1
            return
        ch, seq, pay = raw[0], raw[1], raw[2:-2]
        if ch in (CH_CMD, CH_MORE, CH_TRACE, CH_MEM, CH_LCD) and seq in self.replies:
            self.replies[seq].put((ch, pay))
            if ch == CH_LCD and self.on_lcd:
                self.on_lcd(pay)
        elif ch == CH_LCD and self.on_lcd:
            self.on_lcd(pay)
        elif ch == CH_EVENT:
            s = pay.decode('latin-1')
            self.events.put(s)
            if self.on_event:
                self.on_event(s)
        elif ch == CH_CONS:
            self.console.put(pay)
            if self.on_console:
                self.on_console(pay)
        elif ch == CH_STREAM:
            self.stream.put(pay)
            if self.on_stream:
                self.on_stream(pay)

    def _pinger(self):
        while self.alive:
            time.sleep(0.5)
            if time.time() - self.last_tx > 1.0:
                try:
                    self.cmd('ping', timeout=30)
                except Exception:
                    pass

    def close(self):
        self.alive = False
        try:
            self.ser.close()
        except Exception:
            pass

    # ---------------- commands ----------------
    def _open(self):
        with self.lock:
            self.seq = (self.seq + 1) & 0xFF or 1
            s = self.seq
            self.replies[s] = queue.Queue()
        return s

    def _send(self, ch, seq, payload):
        with self.lock:
            self.ser.write(make_frame(ch, seq, payload))
            self.last_tx = time.time()

    def cmd(self, line, timeout=None):
        """Sends one command, returns the reply text (all parts). Raises LinkError on 'err ...' replies
        only when check() is used."""
        s = self._open()
        try:
            self._send(CH_CMD, s, line.encode())
            parts = []
            t_end = time.time() + (timeout or self.timeout)
            while True:
                try:
                    ch, pay = self.replies[s].get(timeout=max(0.01, t_end - time.time()))
                except queue.Empty:
                    raise LinkError(f'no reply to {line!r}')
                if ch == CH_MORE:
                    parts.append(pay)
                elif ch == CH_CMD:
                    parts.append(pay)
                    return b''.join(parts).decode('latin-1').rstrip('\n')
        finally:
            self.replies.pop(s, None)

    def check(self, line, timeout=None):
        r = self.cmd(line, timeout)
        if r.startswith('err'):
            raise LinkError(f'{line}: {r}')
        return r

    # ---------------- bulk transfers ----------------
    def read_mem(self, addr, n, timeout=None):
        """DUT RAM bytes (port B of the RAM, works while the DUT runs)."""
        s = self._open()
        try:
            self._send(CH_CMD, s, f'mem rd {addr:#x} {n}'.encode())
            data = bytearray()
            text = None
            t_end = time.time() + (timeout or self.timeout)
            while len(data) < n:
                try:
                    ch, pay = self.replies[s].get(timeout=max(0.01, t_end - time.time()))
                except queue.Empty:
                    raise LinkError('memory read timed out')
                if ch == CH_MEM:
                    data += pay[4:]
                elif ch == CH_CMD:
                    text = pay.decode('latin-1')
                    if text.startswith('err'):
                        raise LinkError(text)
                    if not text.startswith('ok mem'):        # small reads come back as hex text
                        for ln in text.splitlines():
                            if ':' in ln:
                                data += bytes(int(x, 16) for x in ln.split(':', 1)[1].split())
                        break
            return bytes(data[:n])
        finally:
            self.replies.pop(s, None)

    def write_mem(self, addr, data):
        """Writes DUT RAM bytes in chunks of 96 (the firmware receive buffer holds 272 bytes)."""
        for i in range(0, len(data), 96):
            self._send(CH_MEM, 0, struct.pack('<I', addr + i) + bytes(data[i:i + 96]))
        self.cmd('ping')                          # ordering: the writes are done when the ping returns

    def read_trace(self, first=0, n=0, timeout=60):
        """Reads the shown capture: returns Trace."""
        s = self._open()
        try:
            self._send(CH_CMD, s, f'cap read {first} {n}'.encode())
            hdr = None
            chunks = []
            reply = None
            t_end = time.time() + timeout
            while True:
                try:
                    ch, pay = self.replies[s].get(timeout=max(0.01, t_end - time.time()))
                except queue.Empty:
                    raise LinkError('trace read timed out')
                if ch == CH_CMD:
                    reply = pay.decode('latin-1')
                    if reply.startswith('err'):
                        raise LinkError(reply)
                elif ch == CH_TRACE:
                    if pay[:4] == b'VDT1':
                        hdr = pay
                    elif pay == b'END':
                        break
                    else:
                        chunks.append(pay)
            return Trace.parse(hdr, chunks)
        finally:
            self.replies.pop(s, None)

    def lcd(self, timeout=30):
        """Asks for the next LCD frame as display-list records; returns (dl words, gdata words, bg)."""
        s = self._open()
        try:
            self._send(CH_CMD, s, b'lcd')
            dl = [0] * (256 * 4)
            gd = [0] * 2048
            t_end = time.time() + timeout
            while True:
                try:
                    ch, pay = self.replies[s].get(timeout=max(0.01, t_end - time.time()))
                except queue.Empty:
                    raise LinkError('LCD frame timed out')
                if ch != CH_LCD:
                    continue
                done, bg = parse_lcd(pay, dl, gd)
                if done:
                    return dl, gd, bg
        finally:
            self.replies.pop(s, None)


def parse_lcd(pay, dl, gd):
    """Applies LCD records C (command), G (gdata word), E (end of frame) to dl / gd."""
    i = 0
    while i < len(pay):
        r = pay[i]
        if r == ord('C'):
            k = pay[i + 1]
            dl[4 * k:4 * k + 4] = struct.unpack_from('<4I', pay, i + 2)
            i += 18
        elif r == ord('G'):
            a, v = struct.unpack_from('<HI', pay, i + 1)
            if a < len(gd):
                gd[a] = v
            i += 7
        elif r == ord('E'):
            return True, struct.unpack_from('<H', pay, i + 1)[0]
        else:
            break
    return False, 0


class Trace:
    """A capture read from the analyzer: samples[i][g] = 36-bit word of group g (only captured groups)."""

    def __init__(self):
        self.groups = []
        self.n = 0
        self.store = 0
        self.tick0 = 0
        self.trig = -1
        self.trig_tick = 0
        self.div = 0
        self.hash = 0
        self.words = {}                  # group -> list of 36-bit words

    @staticmethod
    def parse(hdr, chunks):
        t = Trace()
        if hdr is None:
            raise LinkError('no trace header')
        ng = hdr[4]
        gl = list(hdr[5:21])[:ng]
        n, store = struct.unpack_from('<IB', hdr, 21)
        tick0, trig, trig_tick, div, hsh = struct.unpack_from('<QIQII', hdr, 26)
        t.groups, t.n, t.store, t.tick0 = gl, n, store, tick0
        t.trig = -1 if trig == 0xFFFFFFFF else trig
        t.trig_tick, t.div, t.hash = trig_tick, div, hsh
        for g in gl:
            t.words[g] = [0] * n
        base = None
        for c in chunks:
            pos = struct.unpack_from('<I', c, 0)[0]
            if base is None:
                base = pos
            k = pos - base
            o = 4
            while o + 5 * ng <= len(c) and k < n:
                for gi, g in enumerate(gl):
                    lo, hi = struct.unpack_from('<IB', c, o + 5 * gi)
                    t.words[g][k] = lo | (hi << 32)
                o += 5 * ng
                k += 1
        return t

    def has(self, sig):
        return sig['group'] in self.words

    def values(self, sig):
        w = self.words.get(sig['group'])
        if w is None:
            return None
        m = (1 << sig['width']) - 1
        return [(x >> sig['lsb']) & m for x in w]

    def ticks(self):
        if 15 in self.words:
            return list(self.words[15])
        return [self.tick0 + i for i in range(self.n)]


def write_vcd(path, trace, signals, timescale='1ns', period_ns=None):
    """VCD of the captured signals; time = DUT tick (or ns with period_ns)."""
    sigs = [s for s in signals if trace.has(s) and not s.get('view')]   # views are slices of other signals
    ids = {}
    for i, s in enumerate(sigs):
        k, code = i, ''
        while True:
            code += chr(33 + k % 94)
            k //= 94
            if not k:
                break
        ids[s['name']] = code
    ticks = trace.ticks()
    vals = {s['name']: trace.values(s) for s in sigs}
    with open(path, 'w') as f:
        f.write('$date Verilog_Debugger capture $end\n$version vdbg $end\n')
        f.write(f'$timescale {timescale} $end\n$scope module dut $end\n')
        for s in sigs:
            f.write(f"$var wire {s['width']} {ids[s['name']]} {s['name']} $end\n")
        f.write('$upscope $end\n$enddefinitions $end\n')
        last = {}
        for i in range(trace.n):
            tm = ticks[i] * (period_ns or 1)
            out = []
            for s in sigs:
                v = vals[s['name']][i]
                if last.get(s['name']) == v:
                    continue
                last[s['name']] = v
                if s['width'] == 1:
                    out.append(f"{v}{ids[s['name']]}")
                else:
                    out.append(f"b{v:b} {ids[s['name']]}")
            if out or i == 0:
                f.write(f'#{tm}\n' + '\n'.join(out) + '\n')
