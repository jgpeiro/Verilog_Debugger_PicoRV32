"""Adds the comment header that Gowin's own tools write at the top of a .fs bitstream (part number,
device, checksum, user code) to a bitstream from gowin_pack, so the Gowin Programmer accepts it and shows
the device. The configuration data itself is unchanged.
The Tang Primer 20K carries the C revision of the GW2A-18 (Gowin EDA device GW2A-18C, the one Sipeed's
example projects use), so the open flow builds with apicula's GW2A-18C chip database.
usage: fs_header.py file.fs [title]"""
import sys, time
path = sys.argv[1]
lines = open(path).read().splitlines()
body = [l for l in lines if not l.startswith('//')]
# the configuration checksum sits in the footer command 0x0A; Gowin's default user code equals it
checksum = None
for l in body:
    if len(l) >= 16 and set(l) <= {'0', '1'} and int(l[:8], 2) == 0x0A:
        checksum = int(l, 2) & 0xFFFF
hdr = [
    '//File Title: Bitstream file',
    '//Tool: open-source flow (yosys, nextpnr-himbaechel, apicula gowin_pack)',
    '//Part Number: GW2A-LV18PG256C8/I7',
    '//Device: GW2A-18C',
    '//Device Version: C',
    '//Created Time: ' + time.strftime('%a %b %d %H:%M:%S %Y'),
]
if checksum is not None:
    hdr += ['//CheckSum: 0x%04X' % checksum, '//UserCode: 0x%08X' % checksum]
open(path, 'w').write('\n'.join(hdr + body) + '\n')
print(path, ': header written', '(checksum 0x%04X)' % checksum if checksum is not None else '')
