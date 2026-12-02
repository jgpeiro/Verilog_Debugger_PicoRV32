"""
Firmware-only bitstream update: copies the block RAM contents (INIT_RAM_xx parameters) from a fresh
synthesis netlist into an already placed and routed netlist, so a firmware change does not need another
place and route. Both netlists must come from the same RTL (only the RAM init files may differ).

usage: patch_init.py synth.json routed.json out.json
SPDX-License-Identifier: MIT
"""
import json
import sys


def cells(j):
    out = {}
    for m in j['modules'].values():
        for name, c in m.get('cells', {}).items():
            out[name] = c
    return out


def main():
    syn, routed, out = sys.argv[1:4]
    s = cells(json.load(open(syn)))
    rj = json.load(open(routed))
    r = cells(rj)
    n = changed = 0
    for name, c in r.items():
        p = c.get('parameters', {})
        keys = [k for k in p if k.startswith('INIT_RAM_')]
        if not keys:
            continue
        src = s.get(name)
        if src is None:
            sys.exit(f'{name}: not in {syn} (different RTL?)')
        n += 1
        for k in keys:
            v = src['parameters'].get(k)
            if v is None:
                sys.exit(f'{name}: {k} missing in {syn}')
            if p[k] != v:
                p[k] = v
                changed += 1
    json.dump(rj, open(out, 'w'))
    print(f'{n} block RAMs, {changed} init words replaced -> {out}')


if __name__ == '__main__':
    main()
