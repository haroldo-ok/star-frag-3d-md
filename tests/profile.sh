#!/usr/bin/env bash
# profile.sh - scanlines per drawn frame by stage (P1 turning+walking+firing vs CPU)
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; T="$ROOT/tests/.tmp"; A="$ROOT/tests/artifacts"
"$T/harness" "$T/genesis_plus_gx_libretro.so" "$ROOT/out/rom.bin" 1000 "${1:-100-104:start,260-264:start,450-950:up,450-950:left,450-950:b},ram@600,ram@900" "$A/prof_" >/dev/null 2>&1
python3 - "$A" "$ROOT/out/release/symbol.txt" <<'PY'
import sys, struct, re
a, sym = sys.argv[1], sys.argv[2]
addr = {}
for line in open(sym):
    m = re.match(r'([0-9a-fA-F]+)\s+\S+\s+(\S+)', line)
    if m: addr[m.group(2).split('.')[0]] = int(m.group(1), 16)
def rd(f, name, n, sz):
    d = bytearray(open(f, 'rb').read()); d[0::2], d[1::2] = d[1::2], d[0::2]; o = addr[name] & 0xFFFF
    return struct.unpack('>%d%s' % (n, 'I' if sz == 4 else 'H'), d[o:o + n * sz])
p0 = rd(a + '/prof_600.ram', 'prof', 8, 4); p1 = rd(a + '/prof_900.ram', 'prof', 8, 4)
f0 = rd(a + '/prof_600.ram', 'frames_drawn', 1, 2)[0]; f1 = rd(a + '/prof_900.ram', 'frames_drawn', 1, 2)[0]
n = f1 - f0
names = ['game', 'wait-dma', 'render', 'sprites', 'hud+present', ' (cast)', ' (spr build)']
print('frames %d (%.1f fps)' % (n, n / 300 * 59.92))
for i, nm in enumerate(names):
    print('%-12s %6.1f lines/frame' % (nm, (p1[i] - p0[i]) / max(1, n)))
PY
