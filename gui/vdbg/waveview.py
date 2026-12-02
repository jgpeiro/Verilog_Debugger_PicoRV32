"""
vdbg.waveview - GTKWave-style waveform view: signal names, values at the cursor, waveforms with a time ruler,
primary cursor, marker (with delta), trigger line, bus values, zoom / pan / fit, edge search, radix per row.

Mouse: left click places the cursor, middle click (or shift + left) the marker, wheel scrolls, ctrl + wheel
zooms around the mouse. Keys: + / - zoom, F fit, arrows move the cursor by a sample, ctrl + arrows jump to the
previous / next edge of the selected row, Home / End.
SPDX-License-Identifier: MIT
"""
from PyQt5.QtCore import Qt, QRectF, pyqtSignal
from PyQt5.QtGui import QColor, QFont, QFontMetrics, QPainter, QPen, QPolygonF, QBrush
from PyQt5.QtCore import QPointF
from PyQt5.QtWidgets import QWidget, QSplitter, QHBoxLayout, QScrollBar, QVBoxLayout, QMenu, QAction

from .model import COLOURS, fmt_value

ROW_H = 20
RULER_H = 24
BG = QColor(0, 0, 0)
GRID = QColor(40, 40, 40)
CUR = QColor(255, 224, 74)
MARK = QColor(255, 80, 80)
TRG = QColor(255, 154, 46)
XCOL = QColor(255, 74, 61)


class Rows:
    """The rows shown: signal dicts with their radix, plus the decoded values of the current trace."""

    def __init__(self, table):
        self.table = table
        self.rows = []                   # dicts: sig, radix
        self.trace = None
        self.vals = {}                   # name -> list of values

    def set_trace(self, trace):
        self.trace = trace
        self.vals = {}
        if trace:
            for s in self.table.signals:
                v = trace.values(s)
                if v is not None:
                    self.vals[s['name']] = v

    def n(self):
        return self.trace.n if self.trace else 0

    def value(self, row, i):
        v = self.vals.get(row['sig']['name'])
        if v is None or i < 0 or i >= len(v):
            return None
        return v[i]


class NamePane(QWidget):
    selected = pyqtSignal(int)

    def __init__(self, view):
        super().__init__()
        self.view = view
        self.setMinimumWidth(120)
        self.setContextMenuPolicy(Qt.CustomContextMenu)
        self.customContextMenuRequested.connect(self.menu)

    def paintEvent(self, ev):
        p = QPainter(self)
        v = self.view
        p.fillRect(self.rect(), QColor(255, 255, 255))
        p.fillRect(0, 0, self.width(), RULER_H, QColor(208, 208, 208))
        p.setPen(QColor(30, 30, 30))
        p.drawText(6, 0, self.width() - 6, RULER_H, Qt.AlignVCenter, 'Signals')
        for k, row in enumerate(v.visible_rows()):
            y = RULER_H + k * ROW_H
            i = v.top + k
            if i == v.sel:
                p.fillRect(0, y, self.width(), ROW_H, QColor(47, 95, 168))
                p.setPen(QColor(255, 255, 255))
            else:
                p.setPen(QColor(30, 30, 30))
            s = row['sig']
            label = s['name'] if s['width'] == 1 else f"{s['name']}[{s['width'] - 1}:0]"
            p.drawText(6, y, self.width() - 8, ROW_H, Qt.AlignVCenter, label)
        p.end()

    def mousePressEvent(self, e):
        k = (e.y() - RULER_H) // ROW_H
        if k >= 0:
            self.view.select(self.view.top + k)

    def menu(self, pos):
        v = self.view
        k = (pos.y() - RULER_H) // ROW_H
        i = v.top + k
        if not (0 <= i < len(v.rows.rows)):
            return
        v.select(i)
        m = QMenu(self)
        for r in v.rows.table.radixes:
            a = m.addAction(r)
            a.setCheckable(True)
            a.setChecked(v.rows.rows[i]['radix'] == r)
            a.triggered.connect(lambda _=False, r=r: v.set_radix(i, r))
        m.addSeparator()
        m.addAction('Move up', lambda: v.move_row(i, -1))
        m.addAction('Move down', lambda: v.move_row(i, 1))
        m.addAction('Remove', lambda: v.remove_row(i))
        m.exec_(self.mapToGlobal(pos))


class ValuePane(QWidget):
    def __init__(self, view):
        super().__init__()
        self.view = view
        self.setMinimumWidth(80)
        self.font = QFont('Monospace', 9)
        self.font.setStyleHint(QFont.TypeWriter)

    def paintEvent(self, ev):
        p = QPainter(self)
        v = self.view
        p.fillRect(self.rect(), QColor(250, 250, 250))
        p.fillRect(0, 0, self.width(), RULER_H, QColor(208, 208, 208))
        p.setPen(QColor(30, 30, 30))
        p.drawText(4, 0, self.width() - 6, RULER_H, Qt.AlignVCenter, '@cursor')
        p.setFont(self.font)
        for k, row in enumerate(v.visible_rows()):
            y = RULER_H + k * ROW_H
            val = v.rows.value(row, v.cursor)
            txt = fmt_value(val, row['sig'], row['radix'], v.rows.table.insn) if val is not None else ''
            p.setPen(QColor(48, 96, 160))
            p.drawText(4, y, self.width() - 8, ROW_H, Qt.AlignVCenter | Qt.AlignRight, txt)
        p.end()


class WavePane(QWidget):
    def __init__(self, view):
        super().__init__()
        self.view = view
        self.setMouseTracking(True)
        self.setFocusPolicy(Qt.StrongFocus)
        self.font = QFont('Monospace', 8)
        self.font.setStyleHint(QFont.TypeWriter)
        self.fm = QFontMetrics(self.font)

    # sample <-> x
    def s2x(self, s):
        v = self.view
        return (s - v.left) * v.pps

    def x2s(self, x):
        v = self.view
        return int(v.left + x / v.pps)

    def paintEvent(self, ev):
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing, False)
        v = self.view
        w, h = self.width(), self.height()
        p.fillRect(self.rect(), BG)
        p.fillRect(0, 0, w, RULER_H, QColor(28, 28, 28))
        n = v.rows.n()
        if n:
            self.ruler(p, w, n)
        p.setFont(self.font)
        for k, row in enumerate(v.visible_rows()):
            y = RULER_H + k * ROW_H
            if v.top + k == v.sel:
                p.fillRect(0, y, w, ROW_H, QColor(24, 48, 90))
            self.row(p, row, y, w, n)
        # trigger, marker, cursor
        t = v.rows.trace
        if t and t.trig >= 0:
            self.vline(p, self.s2x(t.trig), TRG, h)
        if v.marker >= 0:
            self.vline(p, self.s2x(v.marker) + v.pps / 2, MARK, h)
        if v.cursor >= 0 and n:
            self.vline(p, self.s2x(v.cursor) + v.pps / 2, CUR, h)
        p.end()

    def vline(self, p, x, col, h):
        if 0 <= x <= self.width():
            p.setPen(QPen(col, 1))
            p.drawLine(int(x), RULER_H - 6, int(x), h)

    def ruler(self, p, w, n):
        v = self.view
        step = 1
        for m in (1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000):
            step = m
            if m * v.pps >= 80:
                break
        ticks = v.rows.trace.ticks()
        s = (max(0, int(v.left)) // step) * step
        p.setFont(self.font)
        while self.s2x(s) < w and s < n:
            x = self.s2x(s)
            if x >= 0:
                p.setPen(QColor(200, 200, 200))
                p.drawLine(int(x), RULER_H - 7, int(x), RULER_H)
                p.setPen(GRID)
                p.drawLine(int(x), RULER_H, int(x), self.height())
                p.setPen(QColor(232, 232, 232))
                p.drawText(int(x) + 3, 2, 120, RULER_H - 8, Qt.AlignLeft | Qt.AlignVCenter, str(ticks[s]))
            s += step

    def row(self, p, row, y, w, n):
        v = self.view
        sig = row['sig']
        col = QColor(*COLOURS.get(sig.get('colour', 'green'), (60, 224, 90)))
        vals = v.rows.vals.get(sig['name'])
        top, bot = y + 3, y + ROW_H - 3
        if not vals:
            p.setPen(QPen(XCOL, 1))
            p.drawText(6, y, w, ROW_H, Qt.AlignVCenter, 'not captured')
            return
        s0 = max(0, int(v.left))
        s1 = min(n - 1, self.x2s(w) + 1)
        if s0 > s1:
            return
        bus = sig['width'] > 1
        # walk the segments
        seg_start = s0
        last = vals[s0]
        s = s0 + 1
        while True:
            if s > s1 or vals[s] != last:
                x0, x1 = self.s2x(seg_start), self.s2x(s)
                if x1 - x0 < 1.0 and s <= s1:
                    # changes faster than a pixel: draw a dense column and skip ahead
                    xc = int(x0)
                    while s <= s1 and int(self.s2x(s)) == xc:
                        s += 1
                    p.setPen(QPen(col, 1))
                    p.drawLine(xc, top, xc, bot)
                    seg_start = s - 1
                    last = vals[seg_start]
                    if s > s1:
                        break
                    continue
                self.segment(p, x0, x1, top, bot, last, sig, row, col, bus, seg_start)
                if s > s1:
                    break
                seg_start = s
                last = vals[s]
            s += 1

    def segment(self, p, x0, x1, top, bot, val, sig, row, col, bus, s):
        ix0, ix1 = int(x0), int(x1)
        if not bus:
            yv = top if val else bot
            p.setPen(QPen(col, 1))
            p.drawLine(ix0, yv, ix1, yv)
            if s > 0:
                prev = self.view.rows.value(row, s - 1)
                if prev is not None and prev != val:
                    p.drawLine(ix0, top, ix0, bot)
            return
        mid = (top + bot) / 2
        sl = min(3, (x1 - x0) / 2)
        poly = QPolygonF([QPointF(x0, mid), QPointF(x0 + sl, top), QPointF(x1 - sl, top), QPointF(x1, mid),
                          QPointF(x1 - sl, bot), QPointF(x0 + sl, bot)])
        p.setPen(QPen(col, 1))
        p.setBrush(Qt.NoBrush)
        p.drawPolygon(poly)
        txt = fmt_value(val, sig, row['radix'], self.view.rows.table.insn)
        tw = self.fm.horizontalAdvance(txt)
        if x1 - x0 > tw + 8:
            p.setPen(QColor(255, 255, 255))
            p.drawText(QRectF(x0, top, x1 - x0, bot - top), Qt.AlignCenter, txt)
        elif x1 - x0 > 14:
            p.setPen(QColor(200, 200, 200))
            p.drawText(QRectF(x0 + 3, top, x1 - x0 - 4, bot - top), Qt.AlignLeft | Qt.AlignVCenter, '…')

    # ---------------- input ----------------
    def mousePressEvent(self, e):
        v = self.view
        if not v.rows.n():
            return
        s = max(0, min(v.rows.n() - 1, self.x2s(e.x())))
        if e.button() == Qt.MiddleButton or (e.button() == Qt.LeftButton and e.modifiers() & Qt.ShiftModifier):
            v.marker = s
        elif e.button() == Qt.LeftButton:
            v.cursor = s
            k = (e.y() - RULER_H) // ROW_H
            if k >= 0:
                v.select(v.top + k)
        v.changed()

    def wheelEvent(self, e):
        v = self.view
        d = e.angleDelta().y()
        if e.modifiers() & Qt.ControlModifier:
            v.zoom(2.0 if d > 0 else 0.5, self.x2s(e.x()))
        else:
            v.left = max(0, v.left - d / 120 * 40 / v.pps)
            v.changed()

    def keyPressEvent(self, e):
        v = self.view
        k = e.key()
        ctrl = e.modifiers() & Qt.ControlModifier
        if k in (Qt.Key_Plus, Qt.Key_Equal):
            v.zoom(2.0)
        elif k == Qt.Key_Minus:
            v.zoom(0.5)
        elif k == Qt.Key_F:
            v.fit()
        elif k == Qt.Key_Left:
            v.edge(-1) if ctrl else v.move_cursor(-1)
        elif k == Qt.Key_Right:
            v.edge(1) if ctrl else v.move_cursor(1)
        elif k == Qt.Key_Up:
            v.select(v.sel - 1)
        elif k == Qt.Key_Down:
            v.select(v.sel + 1)
        elif k == Qt.Key_Home:
            v.cursor = 0
            v.left = 0
            v.changed()
        elif k == Qt.Key_End:
            v.cursor = max(0, v.rows.n() - 1)
            v.ensure_cursor()
        else:
            super().keyPressEvent(e)


class WaveView(QWidget):
    """Names | values | waves with a shared vertical layout and a horizontal scroll bar."""
    cursorMoved = pyqtSignal()

    def __init__(self, table):
        super().__init__()
        self.rows = Rows(table)
        self.left = 0.0
        self.pps = 8.0                       # pixels per sample
        self.cursor = -1
        self.marker = -1
        self.sel = 0
        self.top = 0
        self.names = NamePane(self)
        self.values = ValuePane(self)
        self.waves = WavePane(self)
        sp = QSplitter(Qt.Horizontal)
        sp.addWidget(self.names)
        sp.addWidget(self.values)
        sp.addWidget(self.waves)
        sp.setSizes([170, 110, 700])
        self.hbar = QScrollBar(Qt.Horizontal)
        self.hbar.valueChanged.connect(self._hbar)
        self.vbar = QScrollBar(Qt.Vertical)
        self.vbar.valueChanged.connect(self._vbar)
        lay = QHBoxLayout()
        lay.setContentsMargins(0, 0, 0, 0)
        lay.addWidget(sp)
        lay.addWidget(self.vbar)
        outer = QVBoxLayout(self)
        outer.setContentsMargins(0, 0, 0, 0)
        outer.addLayout(lay)
        outer.addWidget(self.hbar)

    # ---------------- rows ----------------
    def set_rows(self, sigs):
        old = {r['sig']['name']: r['radix'] for r in self.rows.rows}
        self.rows.rows = [{'sig': s, 'radix': old.get(s['name'], s['radix'])} for s in sigs]
        self.sel = min(self.sel, max(0, len(self.rows.rows) - 1))
        self.changed()

    def set_trace(self, trace, keep_view=False):
        self.rows.set_trace(trace)
        n = self.rows.n()
        if not keep_view:
            if trace and trace.trig >= 0:
                self.cursor = trace.trig
            else:
                self.cursor = max(0, n - 1)
            self.fit()
        self.changed()

    def visible_rows(self):
        return self.rows.rows[self.top:self.top + self.nvis()]

    def nvis(self):
        return max(1, (self.waves.height() - RULER_H) // ROW_H)

    def select(self, i):
        if not self.rows.rows:
            return
        self.sel = max(0, min(len(self.rows.rows) - 1, i))
        if self.sel < self.top:
            self.top = self.sel
        if self.sel >= self.top + self.nvis():
            self.top = self.sel - self.nvis() + 1
        self.changed()

    def set_radix(self, i, r):
        self.rows.rows[i]['radix'] = r
        self.changed()

    def move_row(self, i, d):
        j = i + d
        rr = self.rows.rows
        if 0 <= j < len(rr):
            rr[i], rr[j] = rr[j], rr[i]
            self.sel = j
            self.changed()

    def remove_row(self, i):
        del self.rows.rows[i]
        self.changed()

    # ---------------- view ----------------
    def zoom(self, f, about=None):
        n = self.rows.n()
        if about is None:
            about = self.cursor if self.cursor >= 0 else self.left + self.waves.width() / self.pps / 2
        x = (about - self.left) * self.pps
        self.pps = max(1 / 256, min(64.0, self.pps * f))
        self.left = max(0.0, about - x / self.pps)
        self.changed()

    def fit(self):
        n = max(1, self.rows.n())
        self.pps = max(1 / 256, min(64.0, self.waves.width() / n))
        self.left = 0.0
        self.changed()

    def move_cursor(self, d):
        n = self.rows.n()
        if n:
            self.cursor = max(0, min(n - 1, self.cursor + d))
            self.ensure_cursor()

    def ensure_cursor(self):
        vis = self.waves.width() / self.pps
        if self.cursor < self.left:
            self.left = float(self.cursor)
        elif self.cursor >= self.left + vis:
            self.left = self.cursor - vis + 1
        self.changed()

    def edge(self, d):
        if not self.rows.rows:
            return
        row = self.rows.rows[self.sel]
        vals = self.rows.vals.get(row['sig']['name'])
        if not vals or self.cursor < 0:
            return
        v0 = vals[self.cursor]
        s = self.cursor + d
        while 0 <= s < len(vals) and vals[s] == v0:
            s += d
        if 0 <= s < len(vals):
            self.cursor = s
            self.ensure_cursor()

    def go_trigger(self):
        t = self.rows.trace
        if t and t.trig >= 0:
            self.cursor = t.trig
            self.left = max(0.0, t.trig - self.waves.width() / self.pps / 2)
            self.changed()

    def delta(self):
        t = self.rows.trace
        if not t or self.cursor < 0 or self.marker < 0:
            return None
        tk = t.ticks()
        return tk[self.cursor] - tk[self.marker]

    def cursor_tick(self):
        t = self.rows.trace
        if not t or self.cursor < 0 or self.cursor >= t.n:
            return None
        return t.ticks()[self.cursor]

    # ---------------- scroll bars ----------------
    def _hbar(self, v):
        if int(self.left) != v:
            self.left = float(v)
            self._repaint()

    def _vbar(self, v):
        if self.top != v:
            self.top = v
            self._repaint()

    def changed(self):
        n = self.rows.n()
        vis = int(self.waves.width() / self.pps)
        self.hbar.blockSignals(True)
        self.hbar.setRange(0, max(0, n - vis))
        self.hbar.setPageStep(max(1, vis))
        self.hbar.setValue(int(self.left))
        self.hbar.blockSignals(False)
        self.vbar.blockSignals(True)
        self.vbar.setRange(0, max(0, len(self.rows.rows) - self.nvis()))
        self.vbar.setValue(self.top)
        self.vbar.blockSignals(False)
        self._repaint()
        self.cursorMoved.emit()

    def _repaint(self):
        self.names.update()
        self.values.update()
        self.waves.update()

    def resizeEvent(self, e):
        super().resizeEvent(e)
        self.changed()
