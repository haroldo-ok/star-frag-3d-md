#!/usr/bin/env bash
# bench.sh - deterministic renderer benchmark (BENCH build in out_bench/): lines per frame
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; T="$ROOT/tests/.tmp"; A="$ROOT/tests/artifacts"
cd "$ROOT"
make clean >/dev/null 2>&1; make -j8 EXTRA_FLAGS=-DBENCH >/tmp/bench_build.log 2>&1 || { tail /tmp/bench_build.log; exit 1; }
"$T/harness" "$T/genesis_plus_gx_libretro.so" out/rom.bin 1500 "ram@1490,shot@1490" "$A/bench_" >/dev/null 2>&1
python3 - "$A/bench_1490.ram" out/release/symbol.txt <<'PY'
import sys, struct, re
d = bytearray(open(sys.argv[1], 'rb').read()); d[0::2], d[1::2] = d[1::2], d[0::2]
for line in open(sys.argv[2]):
    m = re.match(r'([0-9a-fA-F]+)\s+\S+\s+prof$', line.strip())
    if m: o = int(m.group(1), 16) & 0xFFFF
p = struct.unpack('>8I', d[o:o + 32])
assert p[7] == 1, 'benchmark did not finish'
print('render %.1f lines/frame (cast %.1f), sprites %.1f lines/frame (128 frames)' % (p[2] / 128, p[5] / 128, p[3] / 128))
PY
make clean >/dev/null 2>&1
