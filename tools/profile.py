"""Statistical profile from tb_soc (PROFILE=file): PC histogram -> functions of fw/firmware.elf"""
import sys, subprocess, bisect, collections
syms = []
for line in subprocess.run(['llvm-nm', '-S', '--defined-only', '-n', sys.argv[2]], capture_output=True, text=True).stdout.split('\n'):
    p = line.split()
    if len(p) >= 4 and p[2] in 'tTwW':
        syms.append((int(p[0], 16), int(p[1], 16), p[3]))
syms.sort()
addrs = [s[0] for s in syms]
cnt = collections.Counter(); total = 0
for line in open(sys.argv[1]):
    a, n = line.split(); a = int(a, 16); n = int(n); total += n
    i = bisect.bisect_right(addrs, a) - 1
    name = syms[i][2] if i >= 0 and a < syms[i][0] + max(syms[i][1], 1) else '?'
    cnt[name] += n
for name, n in cnt.most_common(25):
    print(f'{100 * n / total:5.1f}%  {name}')
