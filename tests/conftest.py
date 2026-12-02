"""pytest fixtures: a running whole-chip simulation (build/soc/tb_soc) with its host UART on a TCP port, and a
binary Link to it.   SPDX-License-Identifier: MIT"""
import os
import socket
import subprocess
import sys
import time

import pytest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'gui'))
from vdbg.link import Link  # noqa: E402

TB = os.path.join(ROOT, 'build', 'soc', 'tb_soc')


def free_port():
    s = socket.socket()
    s.bind(('127.0.0.1', 0))
    p = s.getsockname()[1]
    s.close()
    return p


@pytest.fixture(scope='session')
def sim():
    if not os.path.exists(TB):
        pytest.skip('build/soc/tb_soc missing: run tb/build_soc.sh')
    port = free_port()
    log = open(os.path.join(ROOT, 'build', 'tb_soc_pytest.log'), 'w')
    p = subprocess.Popen([TB, '--port', str(port), '--frames', '1000000', '--ppm', '/tmp/vdbg_pytest_', '--every', '0'],
                         cwd=os.path.join(ROOT, 'tb'), stdout=log, stderr=subprocess.STDOUT)
    for _ in range(100):
        try:
            socket.create_connection(('127.0.0.1', port), timeout=0.2).close()
            break
        except OSError:
            time.sleep(0.1)
    yield port
    p.terminate()
    p.wait()


@pytest.fixture(scope='session')
def link(sim):
    time.sleep(0.5)
    lk = Link(f'socket://127.0.0.1:{sim}', timeout=60)
    # 2 Mbaud: the testbench follows the baud register, so only the firmware needs to be told
    r = lk.cmd('baud 2000000')
    assert r.startswith('ok')
    time.sleep(0.2)
    assert lk.cmd('ping') == 'pong'
    yield lk
    lk.close()
