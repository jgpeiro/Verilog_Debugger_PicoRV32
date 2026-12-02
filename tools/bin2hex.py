"""firmware.bin -> 4 byte-lane $readmemh files (ram0..ram3.hex) of N words each"""
import sys, os
data = open(sys.argv[1], 'rb').read()
out, n = sys.argv[2], int(sys.argv[3])
data += bytes((-len(data)) % 4)
assert len(data) <= 4 * n, f'firmware too big: {len(data)} bytes'
data += bytes(4 * n - len(data))
os.makedirs(out, exist_ok=True)
for lane in range(4):
    with open(f'{out}/ram{lane}.hex', 'w') as f:
        f.write('\n'.join('%02x' % data[4 * i + lane] for i in range(n)) + '\n')
print(f'{out}: firmware lanes written')
