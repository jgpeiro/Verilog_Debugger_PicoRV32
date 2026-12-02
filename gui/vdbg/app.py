"""
vdbg.app - Verilog_Debugger desktop controller (PyQt5): GTKWave-style waveform viewer for the analyzer's
captures plus run control, trigger editor, DUT memory / registers / console, breakpoints, LCD mirror and a
command terminal. Talks to the board over the BL702 USB UART (or to tb_soc over socket://host:port).
SPDX-License-Identifier: MIT
"""
import os
import queue
import re
import sys
import threading
import time

from PyQt5.QtCore import Qt, QObject, QTimer, pyqtSignal
from PyQt5.QtGui import QColor, QFont, QImage, QPixmap, QKeySequence
from PyQt5.QtWidgets import (QAction, QApplication, QCheckBox, QComboBox, QDockWidget, QFileDialog, QFormLayout,
                             QGridLayout, QGroupBox, QHBoxLayout, QLabel, QLineEdit, QListWidget, QMainWindow,
                             QMessageBox, QPlainTextEdit, QPushButton, QSpinBox, QTableWidget, QTableWidgetItem,
                             QTabWidget, QToolBar, QTreeWidget, QTreeWidgetItem, QVBoxLayout, QWidget)

from .link import Link, LinkError, write_vcd
from .model import ABI, CAUSES, SignalTable, disasm
from .waveview import WaveView

SPEEDS = [('27 MHz', 0), ('13.5 MHz', 1), ('1 MHz', 26), ('100 kHz', 269), ('1 kHz', 26999), ('10 Hz', 2699999),
          ('1 Hz', 26999999)]
OPS = ['=', '!=', '<', '>', 'rise', 'fall', 'chg', 'off']
MONO = QFont('Monospace', 9)
MONO.setStyleHint(QFont.TypeWriter)


class Bridge(QObject):
    """Signals from the link's reader thread and from the worker thread to the GUI thread."""
    event = pyqtSignal(str)
    console = pyqtSignal(bytes)
    done = pyqtSignal(object, object, object)       # callback, result, error


class Worker:
    """Runs link calls one at a time off the GUI thread."""

    def __init__(self, bridge):
        self.q = queue.Queue()
        self.bridge = bridge
        threading.Thread(target=self._run, daemon=True).start()

    def _run(self):
        while True:
            fn, cb = self.q.get()
            try:
                r, e = fn(), None
            except Exception as ex:          # reported to the GUI thread
                r, e = None, ex
            try:
                self.bridge.done.emit(cb, r, e)
            except RuntimeError:             # the window is gone
                return

    def submit(self, fn, cb=None):
        self.q.put((fn, cb))

    def busy(self):
        return not self.q.empty()


class MainWindow(QMainWindow):
    def __init__(self, url=None):
        super().__init__()
        self.setWindowTitle('Verilog_Debugger')
        self.resize(1280, 820)
        self.table = SignalTable()
        self.link = None
        self.bridge = Bridge()
        self.bridge.event.connect(self.on_event)
        self.bridge.console.connect(self.on_console)
        self.bridge.done.connect(self._done)
        self.worker = Worker(self.bridge)
        self.trace = None
        self.state = '-'

        self.wave = WaveView(self.table)
        self.wave.cursorMoved.connect(self.update_status)
        self.setCentralWidget(self.wave)
        self._toolbar()
        self._signals_dock()
        self._bottom_dock()
        self._trigger_tab()
        self._menus()
        self.status = QLabel('not connected')
        self.statusBar().addWidget(self.status, 1)
        self.curlabel = QLabel('')
        self.statusBar().addPermanentWidget(self.curlabel)
        self.apply_rows()
        self.resizeDocks([self.bottom], [300], Qt.Vertical)
        self.resizeDocks([self.sigdock], [280], Qt.Horizontal)
        self.poll = QTimer(self)
        self.poll.timeout.connect(self.poll_status)
        self.poll.start(700)
        if url:
            self.url.setCurrentText(url)
            self.connect_link()

    # ================================================================ layout
    def _toolbar(self):
        tb = QToolBar('main')
        tb.setMovable(False)
        self.addToolBar(tb)
        self.url = QComboBox()
        self.url.setEditable(True)
        self.url.setMinimumWidth(220)
        try:
            from serial.tools import list_ports
            for p in list_ports.comports():
                self.url.addItem(p.device)
        except Exception:
            pass
        self.url.addItem('socket://localhost:5555')
        tb.addWidget(self.url)
        self.baud = QComboBox()
        self.baud.addItems(['1000000', '1500000', '115200'])
        tb.addWidget(self.baud)
        tb.addAction('Connect', self.connect_link)
        tb.addSeparator()
        tb.addAction('Run', lambda: self.cmd('run'))
        tb.addAction('Halt', lambda: self.cmd('halt'))
        tb.addAction('Step', lambda: self.cmd('step insn 1'))
        tb.addAction('Step clk', lambda: self.cmd('step clk 1'))
        tb.addAction('Reset', lambda: self.cmd('reset'))
        tb.addAction('Reset+halt', lambda: self.cmd('reset halt'))
        self.speed = QComboBox()
        self.speed.addItems([s for s, _ in SPEEDS])
        self.speed.activated.connect(lambda i: self.cmd(f'run div {SPEEDS[i][1]}') if self.state == 'halted'
                                     else self.cmd(f'halt; run div {SPEEDS[i][1]}', multi=True))
        tb.addWidget(QLabel(' clock '))
        tb.addWidget(self.speed)
        tb.addSeparator()
        self.mode = QComboBox()
        self.mode.addItems(['single', 'roll', 'stream'])
        self.store = QComboBox()
        self.store.addItems(['every', 'change', 'qual', 'xfer'])
        self.pos = QSpinBox()
        self.pos.setRange(0, 100)
        self.pos.setValue(25)
        self.pos.setSuffix(' % pre')
        for w in (QLabel(' capture '), self.mode, self.store, self.pos):
            tb.addWidget(w)
        tb.addAction('Arm', self.arm)
        tb.addAction('Stop', lambda: self.cmd('cap stop', then=self.read_trace))
        tb.addAction('Read', self.read_trace)
        tb.addSeparator()
        tb.addAction('Fit', self.wave.fit)
        tb.addAction('Zoom +', lambda: self.wave.zoom(2))
        tb.addAction('Zoom -', lambda: self.wave.zoom(0.5))
        tb.addAction('Trigger', self.wave.go_trigger)
        tb.addAction('◀ edge', lambda: self.wave.edge(-1))
        tb.addAction('edge ▶', lambda: self.wave.edge(1))

    def _signals_dock(self):
        d = QDockWidget('Signals (capture set)', self)
        self.sigdock = d
        w = QWidget()
        v = QVBoxLayout(w)
        self.tree = QTreeWidget()
        self.tree.setHeaderLabels(['signal', 'bits', 'radix', 'scope'])
        self.tree.setColumnWidth(0, 170)
        self.items = {}
        for g, gname in enumerate(self.table.groups):
            gi = QTreeWidgetItem(self.tree, [f'G{g} {gname}', '36', '', ''])
            gi.setFlags(gi.flags() | Qt.ItemIsAutoTristate | Qt.ItemIsUserCheckable)
            for s in self.table.in_group(g):
                it = QTreeWidgetItem(gi, [s['name'], f"{s['lsb'] + s['width'] - 1}:{s['lsb']}", s['radix'], s['scope']])
                it.setFlags(it.flags() | Qt.ItemIsUserCheckable)
                it.setCheckState(0, Qt.Checked if s['enabled'] else Qt.Unchecked)
                if s.get('view'):
                    it.setForeground(0, QColor(120, 120, 120))
                self.items[s['name']] = it
            gi.setExpanded(g in (0, 1, 2, 4, 6))
        self.tree.itemChanged.connect(lambda *_: self.apply_rows())
        v.addWidget(self.tree)
        h = QHBoxLayout()
        b = QPushButton('Send set to the analyzer')
        b.clicked.connect(self.send_set)
        h.addWidget(b)
        b = QPushButton('Defaults')
        b.clicked.connect(self.defaults)
        h.addWidget(b)
        v.addLayout(h)
        self.depth = QLabel('')
        v.addWidget(self.depth)
        d.setWidget(w)
        self.addDockWidget(Qt.LeftDockWidgetArea, d)

    def _trigger_tab(self):
        w = QWidget()
        g = QGridLayout(w)
        names = [s['name'] for s in self.table.signals if not s.get('view')]
        self.mu = []
        g.addWidget(QLabel('match units: signal, op, value, mask'), 0, 0, 1, 4)
        for i in range(4):
            sig = QComboBox()
            sig.addItems(names)
            sig.setEditable(True)
            op = QComboBox()
            op.addItems(OPS)
            op.setCurrentIndex(7)
            val = QLineEdit('0')
            mask = QLineEdit('')
            mask.setPlaceholderText('all bits')
            for k, x in enumerate((QLabel(f'M{i}'), sig, op, val, mask)):
                g.addWidget(x, 1 + i, k)
            self.mu.append((sig, op, val, mask))
        g.addWidget(QLabel('sequence: expression of m0..m3 (! & | ^), count, last'), 5, 0, 1, 5)
        self.lv = []
        for l in range(4):
            e = QLineEdit('m0' if l == 0 else '')
            c = QSpinBox()
            c.setRange(1, 65535)
            last = QCheckBox('last')
            last.setChecked(l == 0)
            for k, x in enumerate((QLabel(f'L{l}'), e, c, last)):
                g.addWidget(x, 6 + l, k)
            self.lv.append((e, c, last))
        self.action = QComboBox()
        self.action.addItems(['stop', 'halt', 'done', 'both'])
        g.addWidget(QLabel('on trigger'), 10, 0)
        g.addWidget(self.action, 10, 1)
        b = QPushButton('Apply and arm')
        b.clicked.connect(self.apply_trigger)
        g.addWidget(b, 10, 2, 1, 3)
        g.setColumnStretch(1, 2)
        g.setColumnStretch(3, 2)
        g.setColumnStretch(4, 2)
        self.tabs.insertTab(0, w, 'Trigger')
        self.tabs.setCurrentIndex(0)

    def _bottom_dock(self):
        d = QDockWidget('DUT', self)
        self.tabs = QTabWidget()
        # console
        self.cons = QPlainTextEdit()
        self.cons.setReadOnly(True)
        self.cons.setFont(MONO)
        self.cons.setMaximumBlockCount(5000)
        self.tabs.addTab(self.cons, 'Console')
        # registers + code
        w = QWidget()
        h = QHBoxLayout(w)
        self.regs = QTableWidget(33, 2)
        self.regs.setHorizontalHeaderLabels(['register', 'value'])
        self.regs.verticalHeader().setVisible(False)
        self.regs.setFont(MONO)
        self.code = QListWidget()
        self.code.setFont(MONO)
        self.code.itemDoubleClicked.connect(self.toggle_bp_line)
        v = QVBoxLayout()
        v.addWidget(self.code)
        hb = QHBoxLayout()
        for txt, fn in (('Refresh', self.refresh_regs), ('Run to line', self.run_to_line), ('Step', lambda: self.cmd('step insn 1', then=self.refresh_regs))):
            b = QPushButton(txt)
            b.clicked.connect(fn)
            hb.addWidget(b)
        v.addLayout(hb)
        h.addWidget(self.regs, 1)
        h.addLayout(v, 2)
        self.tabs.addTab(w, 'Registers / code')
        # memory
        w = QWidget()
        v = QVBoxLayout(w)
        hb = QHBoxLayout()
        self.maddr = QLineEdit('0x0')
        self.mlen = QSpinBox()
        self.mlen.setRange(16, 4096)
        self.mlen.setValue(256)
        self.mlen.setSingleStep(16)
        b = QPushButton('Read')
        b.clicked.connect(self.read_memory)
        self.mwrite = QLineEdit('')
        self.mwrite.setPlaceholderText('write: address byte byte ...')
        self.mwrite.returnPressed.connect(self.write_memory)
        for x in (QLabel('address'), self.maddr, QLabel('bytes'), self.mlen, b, self.mwrite):
            hb.addWidget(x)
        v.addLayout(hb)
        self.mem = QPlainTextEdit()
        self.mem.setReadOnly(True)
        self.mem.setFont(MONO)
        v.addWidget(self.mem)
        self.tabs.addTab(w, 'Memory')
        # breakpoints / watchpoints
        w = QWidget()
        v = QVBoxLayout(w)
        self.bps = QListWidget()
        self.bps.setFont(MONO)
        v.addWidget(self.bps)
        hb = QHBoxLayout()
        self.bpaddr = QLineEdit()
        self.bpaddr.setPlaceholderText('address')
        for txt, fn in (('Add', lambda: self.cmd(f'bp add {self.bpaddr.text()}', then=self.refresh_bps)),
                        ('Delete', lambda: self.cmd(f'bp del {self.bpaddr.text()}', then=self.refresh_bps)),
                        ('Clear', lambda: self.cmd('bp clear', then=self.refresh_bps)),
                        ('List', self.refresh_bps)):
            b = QPushButton(txt)
            b.clicked.connect(fn)
            hb.addWidget(b)
        hb.insertWidget(0, self.bpaddr)
        v.addLayout(hb)
        hb = QHBoxLayout()
        self.wp = QLineEdit('wp 0 0x0f00 0x0fff w')
        b = QPushButton('Set watchpoint')
        b.clicked.connect(lambda: self.cmd(self.wp.text()))
        hb.addWidget(self.wp)
        hb.addWidget(b)
        v.addLayout(hb)
        self.tabs.addTab(w, 'Breakpoints')
        # LCD mirror
        w = QWidget()
        v = QVBoxLayout(w)
        self.lcd = QLabel('LCD mirror: press Refresh')
        self.lcd.setMinimumSize(480, 272)
        self.lcd.setAlignment(Qt.AlignCenter)
        hb = QHBoxLayout()
        b = QPushButton('Refresh')
        b.clicked.connect(self.refresh_lcd)
        self.lcd_auto = QCheckBox('auto')
        hb.addWidget(b)
        hb.addWidget(self.lcd_auto)
        for name, m in (('S1', 's1'), ('S2', 's2'), ('S3', 's3'), ('S2+S3', 's2+s3'), ('hold S1', 's1 hold')):
            bb = QPushButton(name)
            bb.clicked.connect(lambda _=False, m=m: self.cmd(f'key {m}'))
            hb.addWidget(bb)
        v.addWidget(self.lcd)
        v.addLayout(hb)
        self.tabs.addTab(w, 'LCD')
        # events + terminal
        w = QWidget()
        v = QVBoxLayout(w)
        self.log = QPlainTextEdit()
        self.log.setReadOnly(True)
        self.log.setFont(MONO)
        self.log.setMaximumBlockCount(5000)
        self.term = QLineEdit()
        self.term.setPlaceholderText('command (help)')
        self.term.returnPressed.connect(self.terminal)
        v.addWidget(self.log)
        v.addWidget(self.term)
        self.tabs.addTab(w, 'Terminal')
        d.setWidget(self.tabs)
        self.addDockWidget(Qt.BottomDockWidgetArea, d)
        self.bottom = d
        self.lcd_timer = QTimer(self)
        self.lcd_timer.timeout.connect(lambda: self.lcd_auto.isChecked() and self.refresh_lcd())
        self.lcd_timer.start(1000)

    def _menus(self):
        m = self.menuBar().addMenu('&File')
        a = m.addAction('Export VCD...', self.export_vcd)
        a.setShortcut(QKeySequence('Ctrl+E'))
        m.addAction('Save LCD image...', self.save_lcd)
        m.addSeparator()
        m.addAction('Quit', self.close)
        m = self.menuBar().addMenu('&View')
        m.addAction('Fit', self.wave.fit, 'F')
        m.addAction('Zoom in', lambda: self.wave.zoom(2), '+')
        m.addAction('Zoom out', lambda: self.wave.zoom(0.5), '-')
        m.addAction('Go to trigger', self.wave.go_trigger, 'T')
        m.addAction('Marker at cursor', self.marker_here, 'M')

    # ================================================================ link
    def connect_link(self):
        if self.link:
            self.link.close()
            self.link = None
        url = self.url.currentText().strip()
        try:
            self.link = Link(url, baud=115200, timeout=30)
            self.link.on_event = self.bridge.event.emit
            self.link.on_console = self.bridge.console.emit
            r = self.link.cmd('ver')
            want = int(self.baud.currentText())
            if want != 115200:
                self.link.cmd(f'baud {want}')
                time.sleep(0.05)
                if not url.startswith('socket://'):
                    self.link.ser.baudrate = want
                self.link.cmd('ping')
            self.logline(f'connected: {r}')
            m = re.search(r'probes ([0-9A-F]{8})', r)
            if m and int(m.group(1), 16) != self.table.hash:
                self.logline('warning: the analyzer was built with another probe table (signals.json)')
            self.status.setText(f'connected to {url}')
            self.refresh_bps()
        except Exception as e:
            self.link = None
            QMessageBox.warning(self, 'Connect', f'{url}: {e}')

    def cmd(self, line, then=None, multi=False):
        """Runs one command (or several separated by ';' with multi) in the worker; logs the reply."""
        if not self.link:
            self.logline('not connected')
            return
        lines = [x.strip() for x in line.split(';')] if multi else [line]

        def job():
            return [(l, self.link.cmd(l)) for l in lines]

        def done(res):
            for l, r in res:
                self.logline(f'> {l}\n{r}')
            if then:
                then()
        self.worker.submit(job, done)

    def _done(self, cb, r, e):
        if e is not None:
            self.logline(f'error: {e}')
            return
        if cb:
            cb(r)

    def logline(self, s):
        self.log.appendPlainText(s)

    def on_event(self, s):
        self.logline(f'! {s}')
        if s.startswith('done'):
            self.read_trace()
        if s.startswith('halt'):
            self.refresh_regs()

    def on_console(self, b):
        self.cons.moveCursor(self.cons.textCursor().End)
        self.cons.insertPlainText(b.decode('latin-1').replace('\r', ''))

    def poll_status(self):
        if not self.link or self.worker.busy():
            return

        def done(r):
            m = re.search(r'state (\w+) cause (\w+) pc 0x([0-9a-f]+) tick (\d+)', r or '')
            if m:
                self.state = m.group(1)
                self.status.setText(f'{m.group(1)} ({m.group(2)})  pc 0x{m.group(3)}  tick {int(m.group(4)):,}'.replace(',', ' '))
        self.worker.submit(lambda: self.link.cmd('status'), done)

    def terminal(self):
        t = self.term.text().strip()
        self.term.clear()
        if t:
            self.cmd(t)

    # ================================================================ signals and capture
    def checked(self):
        return [s for s in self.table.signals if self.items[s['name']].checkState(0) == Qt.Checked]

    def apply_rows(self):
        sigs = self.checked()
        groups = {s['group'] for s in sigs}
        n = len(groups)
        depth = 512 * (8 // n) if 0 < n <= 8 else (4096 if n == 0 else 0)
        self.depth.setText(f'{len(sigs)} signals in {n} groups: depth {depth}' if depth else f'{n} groups: too many (8 at most)')
        self.wave.set_rows(sigs)

    def defaults(self):
        for s in self.table.signals:
            self.items[s['name']].setCheckState(0, Qt.Checked if s['enabled'] else Qt.Unchecked)

    def send_set(self, then=None):
        on = [s['name'] for s in self.checked()]
        lines = ['sig dis *']
        for i in range(0, len(on), 8):
            lines.append('sig en ' + ' '.join(on[i:i + 8]))
        self.cmd('; '.join(lines), multi=True, then=then)

    def arm(self):
        lines = [f'cap mode {self.mode.currentText()}', f'cap store {self.store.currentText()}',
                 f'cap pos {self.pos.value()}', 'cap arm']
        self.send_set(then=lambda: self.cmd('; '.join(lines), multi=True))

    def apply_trigger(self):
        lines = []
        for i, (sig, op, val, mask) in enumerate(self.mu):
            l = f'trig mu {i} {sig.currentText()} {op.currentText()} {val.text() or 0}'
            if mask.text().strip():
                l += f' mask {mask.text().strip()}'
            lines.append(l)
        for l, (e, c, last) in enumerate(self.lv):
            if e.text().strip():
                lines.append(f'trig level {l} {e.text().strip()} count {c.value()}' + (' last' if last.isChecked() else ''))
        lines.append(f'trig action {self.action.currentText()}')
        self.mode.setCurrentText('single')
        self.cmd('; '.join(lines), multi=True, then=self.arm)

    def read_trace(self):
        if not self.link:
            return
        self.worker.submit(lambda: self.link.read_trace(), self.got_trace)

    def got_trace(self, t):
        self.trace = t
        self.wave.set_trace(t)
        self.logline(f'trace: {t.n} samples, groups {t.groups}, trigger {t.trig}')

    def marker_here(self):
        self.wave.marker = self.wave.cursor
        self.wave.changed()

    def update_status(self):
        tk = self.wave.cursor_tick()
        d = self.wave.delta()
        s = f'cursor {tk}' if tk is not None else ''
        if d is not None:
            s += f'   marker delta {d} ticks'
        self.curlabel.setText(s)

    def export_vcd(self):
        if not self.trace:
            QMessageBox.information(self, 'Export VCD', 'no capture yet')
            return
        p, _ = QFileDialog.getSaveFileName(self, 'Export VCD', 'capture.vcd', 'VCD (*.vcd)')
        if p:
            write_vcd(p, self.trace, self.table.signals)
            self.logline(f'wrote {p}')

    # ================================================================ DUT views
    def refresh_regs(self):
        if not self.link:
            return

        def job():
            r = self.link.cmd('reg')
            st = self.link.cmd('status')
            pc = int(re.search(r'pc 0x([0-9a-f]+)', st).group(1), 16)
            base = max(0, (pc - 24) & ~1)
            code = self.link.read_mem(base, 64)
            return r, pc, base, code

        def done(res):
            r, pc, base, code = res
            vals = re.findall(r'x(\d+)\s+(\S+)\s+([0-9a-f]{8})', r)
            for k, (n, abi, v) in enumerate(vals):
                self.regs.setItem(k, 0, QTableWidgetItem(f'x{n} {abi}'))
                self.regs.setItem(k, 1, QTableWidgetItem(v))
            self.regs.setItem(32, 0, QTableWidgetItem('pc'))
            self.regs.setItem(32, 1, QTableWidgetItem(f'{pc:08x}'))
            self.code.clear()
            a = base
            while a + 4 <= base + len(code):
                o = a - base
                w = int.from_bytes(code[o:o + 4], 'little')
                txt, sz = disasm(a, w)
                mark = '>' if a == pc else ' '
                self.code.addItem(f'{mark} {a:04x}  {txt}')
                self.code.item(self.code.count() - 1).setData(Qt.UserRole, a)
                a += sz
        self.worker.submit(job, done)

    def toggle_bp_line(self, item):
        a = item.data(Qt.UserRole)
        self.cmd(f'bp add {a:#x}', then=self.refresh_bps)

    def run_to_line(self):
        it = self.code.currentItem()
        if it:
            self.cmd(f"runto addr {it.data(Qt.UserRole):#x}")

    def refresh_bps(self):
        if not self.link:
            return

        def done(r):
            self.bps.clear()
            self.bps.addItems((r or '').splitlines())
        self.worker.submit(lambda: self.link.cmd('bp list'), done)

    def read_memory(self):
        if not self.link:
            return
        a = int(self.maddr.text(), 0)
        n = self.mlen.value()

        def done(data):
            out = []
            for i in range(0, len(data), 16):
                row = data[i:i + 16]
                hx = ' '.join(f'{b:02x}' for b in row)
                asc = ''.join(chr(b) if 32 <= b < 127 else '.' for b in row)
                out.append(f'{a + i:08x}: {hx:<47}  {asc}')
            self.mem.setPlainText('\n'.join(out))
        self.worker.submit(lambda: self.link.read_mem(a, n), done)

    def write_memory(self):
        t = self.mwrite.text().split()
        if len(t) >= 2:
            self.cmd('mem wr! ' + ' '.join(t), then=self.read_memory)

    def refresh_lcd(self):
        if not self.link or self.worker.busy():
            return

        def job():
            from .lcd import render, to_rgb888
            dl, gd, bg = self.link.lcd()
            return to_rgb888(render(dl, gd, bg))

        def done(rgb):
            self.lcd_rgb = rgb
            img = QImage(rgb, 480, 272, 480 * 3, QImage.Format_RGB888)
            self.lcd.setPixmap(QPixmap.fromImage(img.copy()))
        self.worker.submit(job, done)

    def save_lcd(self):
        pm = self.lcd.pixmap()
        if pm is None:
            return
        p, _ = QFileDialog.getSaveFileName(self, 'Save LCD image', 'lcd.png', 'PNG (*.png)')
        if p:
            pm.save(p)


def main(argv=None):
    import argparse
    ap = argparse.ArgumentParser(description='Verilog_Debugger controller')
    ap.add_argument('port', nargs='?', help='serial port or socket://host:port (tb_soc)')
    a = ap.parse_args(argv)
    app = QApplication(sys.argv[:1])
    w = MainWindow(a.port)
    w.show()
    return app.exec_()
