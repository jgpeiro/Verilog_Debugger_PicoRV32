"""Raw link probe: prints every byte the analyzer sends, in hex, for text and binary commands.
usage: python link_probe.py COM5   (or socket://localhost:5555 for tb_soc)"""
import sys, time, serial
sys.path.insert(0, __file__.rsplit('\\', 1)[0].rsplit('/', 1)[0])
from vdbg.link import make_frame


def dump(tag, ser, secs=1.5):
    end, data = time.time() + secs, b''
    while time.time() < end:
        data += ser.read(4096)
    print(f'{tag}: {len(data)} bytes')
    for i in range(0, len(data), 16):
        chunk = data[i:i + 16]
        print('   ', chunk.hex(' '), ' ', ''.join(chr(c) if 32 <= c < 127 else '.' for c in chunk))


ser = serial.serial_for_url(sys.argv[1], baudrate=115200, timeout=0.05)
dump('idle', ser, 1)
ser.write(b'ver\r'); dump('text ver', ser)
ser.write(b'ping\r'); dump('text ping', ser)
ser.write(b'\r\x00')                                    # binary mode from here
for seq, c in [(1, b'ver'), (2, b'ping'), (3, b'ping'), (4, b'ver')]:
    ser.write(make_frame(0, seq, c)); dump(f'binary {c.decode()} (seq {seq})', ser)
time.sleep(2.5)                                          # back to text mode after 2 s without frames
ser.write(b'ping\r'); dump('text ping after 2.5 s', ser)
