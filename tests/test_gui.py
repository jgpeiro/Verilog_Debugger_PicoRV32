"""The Qt5 controller, headless (QT_QPA_PLATFORM=offscreen), against its own simulation; saves screenshots
to build/gui_*.png.   SPDX-License-Identifier: MIT"""
import os
import subprocess
import time

import pytest

os.environ.setdefault('QT_QPA_PLATFORM', 'offscreen')
from conftest import ROOT, TB, free_port  # noqa: E402


def pump(app, secs, cond=None):
    t = time.time() + secs
    while time.time() < t:
        app.processEvents()
        time.sleep(0.02)
        if cond and cond():
            return True
    return False


@pytest.fixture(scope='module')
def gui():
    if not os.path.exists(TB):
        pytest.skip('tb_soc missing')
    from PyQt5.QtWidgets import QApplication
    from vdbg.app import MainWindow
    port = free_port()
    p = subprocess.Popen([TB, '--port', str(port), '--frames', '1000000'], cwd=os.path.join(ROOT, 'tb'),
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    app = QApplication.instance() or QApplication([])
    w = MainWindow()
    w.resize(1400, 900)
    w.show()
    w.url.setCurrentText(f'socket://127.0.0.1:{port}')
    w.baud.setCurrentText('1500000')
    w.connect_link()
    assert w.link is not None
    yield app, w
    w.link.close()
    p.terminate()
    p.wait()


def test_capture_view(gui):
    app, w = gui
    w.mode.setCurrentText('roll')
    w.arm()
    pump(app, 6)
    w.cmd('halt')
    pump(app, 3)
    w.read_trace()
    assert pump(app, 60, lambda: w.trace is not None)
    assert w.trace.n > 100
    w.wave.zoom(4)
    w.wave.select(2)
    w.wave.edge(1)
    w.wave.marker = max(0, w.wave.cursor - 10)
    w.wave.changed()
    pump(app, 1)
    w.grab().save(os.path.join(ROOT, 'build', 'gui_wave.png'))


def test_registers_memory_lcd(gui):
    app, w = gui
    w.refresh_regs()
    assert pump(app, 30, lambda: w.code.count() > 5)
    w.tabs.setCurrentIndex(2)
    pump(app, 0.5)
    w.grab().save(os.path.join(ROOT, 'build', 'gui_regs.png'))
    w.maddr.setText('0x0')
    w.read_memory()
    assert pump(app, 30, lambda: w.mem.toPlainText().startswith('00000000:'))
    w.tabs.setCurrentIndex(5)
    w.refresh_lcd()
    assert pump(app, 60, lambda: w.lcd.pixmap() is not None and not w.lcd.pixmap().isNull())
    w.grab().save(os.path.join(ROOT, 'build', 'gui_lcd.png'))
    w.lcd.pixmap().save(os.path.join(ROOT, 'build', 'lcd_mirror.png'))
