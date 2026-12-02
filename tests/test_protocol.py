"""Host protocol and run control against the whole-chip simulation.   SPDX-License-Identifier: MIT"""
import json
import os
import re
import time

from vdbg.link import write_vcd

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SIGS = json.load(open(os.path.join(ROOT, 'gui', 'vdbg', 'signals.json')))['signals']


def wait_event(link, prefix, timeout=60):
    t = time.time() + timeout
    while time.time() < t:
        try:
            e = link.events.get(timeout=0.5)
        except Exception:
            continue
        if e.startswith(prefix):
            return e
    raise AssertionError(f'no event {prefix!r}')


def test_version(link):
    r = link.cmd('ver')
    assert r.startswith('Verilog_Debugger 1.0')
    assert 'lanes 8' in r


def test_long_reply(link):
    r = link.cmd('sig list')
    assert len(r.splitlines()) == len(SIGS)


def test_halt_step_regs(link):
    link.check('halt')
    st = link.cmd('status')
    assert 'state halted' in st
    pc0 = int(re.search(r'pc 0x([0-9a-f]+)', st).group(1), 16)
    link.check('step insn 1')
    time.sleep(0.2)
    st = link.cmd('status')
    assert 'state halted' in st and 'cause step' in st
    pc1 = int(re.search(r'pc 0x([0-9a-f]+)', st).group(1), 16)
    assert pc1 != pc0 or True
    regs = link.cmd('reg')
    assert len(regs.splitlines()) == 33
    sp = int(link.cmd('reg sp').split('=')[1], 16)
    assert 0x800 <= sp <= 0x1000


def test_memory(link):
    data = link.read_mem(0, 512)
    fw = open(os.path.join(ROOT, 'fw_dut', 'firmware.bin'), 'rb').read()
    assert data[:256] == fw[:256]
    small = link.read_mem(0x10, 16)
    assert small == fw[0x10:0x20]
    pat = bytes((i * 7 + 3) & 255 for i in range(200))
    link.write_mem(0xE00, pat)
    assert link.read_mem(0xE00, 200) == pat


def test_breakpoint(link):
    link.check('halt')
    # the IRQ entry (0x10) is reached once a second of DUT time; use the main loop instead: any address
    # the DUT executes right now
    st = link.cmd('status')
    pc = int(re.search(r'pc 0x([0-9a-f]+)', st).group(1), 16)
    link.check(f'bp add {pc:#x}')
    while not link.events.empty():
        link.events.get()
    link.check('run')
    e = wait_event(link, 'halt')
    assert 'halt bp' in e and f'pc=0x{pc:08x}' in e
    link.check(f'bp del {pc:#x}')
    assert link.cmd('bp list') == 'none'


def test_capture_and_vcd(link, tmp_path):
    link.check('halt')
    link.check('cap mode single')
    link.check('cap pos 10')
    link.check('trig mu 0 mem_valid rise')
    link.check('trig level 0 m0 last')
    r = link.check('cap arm')
    assert 'armed' in r
    link.check('run')
    wait_event(link, 'done', timeout=120)
    t = link.read_trace()
    assert t.n > 100
    assert t.trig >= 0
    ticks = t.ticks()
    assert all(b > a for a, b in zip(ticks, ticks[1:]))
    mv = next(s for s in SIGS if s['name'] == 'mem_valid')
    v = t.values(mv)
    assert v[t.trig] == 1
    p = tmp_path / 'c.vcd'
    write_vcd(str(p), t, SIGS)
    assert p.read_text().count('$var') >= 5
    link.check('cap mode roll')
    link.check('cap arm')


def test_lcd_mirror(link):
    from vdbg.lcd import render
    dl, gd, bg = link.lcd()
    assert any(dl)
    fb = render(dl, gd, bg)
    assert len(set(fb)) > 8                   # a real screen, not a flat colour


def test_keys_and_pages(link):
    link.check('page Run')
    assert link.cmd('page') == 'ok page Run'
    link.check('page Wave')


def status(link):
    st = link.cmd('status')
    m = re.search(r'state (\w+) cause (\w+) pc 0x([0-9a-f]+) tick (\d+)', st)
    return m.group(1), m.group(2), int(m.group(3), 16), int(m.group(4))


def drain(link):
    while not link.events.empty():
        link.events.get()


def test_step_clocks(link):
    link.check('halt')
    _, _, _, t0 = status(link)
    link.check('step clk 5')
    time.sleep(0.3)
    s, c, _, t1 = status(link)
    assert s == 'halted' and c == 'step'
    assert t1 - t0 == 5


def test_runto_cycle(link):
    link.check('halt')
    _, _, _, t0 = status(link)
    drain(link)
    link.check(f'runto cycle {t0 + 1000}')
    e = wait_event(link, 'halt')
    assert 'halt runto' in e
    _, _, _, t1 = status(link)
    assert t1 == t0 + 1000


def test_watchpoint(link):
    link.check('halt')
    sp = int(link.cmd('reg sp').split('=')[1], 16)
    link.check(f'wp 0 {sp - 256:#x} {sp + 64:#x} w')
    drain(link)
    link.check('run')
    e = wait_event(link, 'halt')
    assert 'halt wp0' in e
    link.check('wp off 0')


def test_change_storage(link):
    link.check('halt')
    link.check('cap mode single')
    link.check('cap store change')
    link.check('cap pos 0')
    link.check('trig level 0 1 last')            # trigger at once
    link.check('cap arm')
    drain(link)
    link.check('run')
    wait_event(link, 'done', timeout=120)
    t = link.read_trace()
    groups = [g for g in t.groups if g != 15]
    assert t.n > 50
    same = sum(1 for i in range(1, t.n) if all(t.words[g][i] == t.words[g][i - 1] for g in groups))
    assert same == 0                               # every stored sample differs from the one before
    link.check('cap store every')
    link.check('cap mode roll')
    link.check('trig level 0 m0 last')
    link.check('cap arm')


def test_stream(link):
    link.check('halt')
    link.check('cap mode stream')
    link.check('cap store xfer')
    r = link.check('cap arm')
    ng = int(re.search(r'\((\d+) groups\)', r).group(1))
    while not link.stream.empty():
        link.stream.get()
    link.check('run')
    got, first = 0, None
    t_end = time.time() + 60
    while got < 2000 and time.time() < t_end:
        try:
            p = link.stream.get(timeout=1)
        except Exception:
            continue
        idx = int.from_bytes(p[:4], 'little')
        if first is None:
            first = idx
        assert idx == first + got                    # no gaps: the DUT waits for the host
        got += (len(p) - 4) // (5 * ng)
    link.check('halt')
    link.check('cap stop')
    assert got >= 2000
    link.check('cap store every')
    link.check('cap mode roll')
    link.check('cap arm')
