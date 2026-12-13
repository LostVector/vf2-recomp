"""Download the Daytona PGO training counter files from the Mini.

The instrumented binary writes to /run/daytona/trial/pgo. Clear that directory
before each course so the counters do not accumulate, then run this with the
course name to copy the .gcda into build/daytona/pgo/training-<course>.

Usage: python tools/acm/pull-pgo-daytona.py COURSE [--clear]
"""
import argparse, pathlib, sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/acm'))
from usb_client import Client

ap = argparse.ArgumentParser()
ap.add_argument('course')
ap.add_argument('--clear', action='store_true', help='remove the device-side pgo dir')
a = ap.parse_args()

c = Client()
remote = '/run/daytona/trial/pgo'
if a.clear:
    c.execute(f'/stock/bin/busybox rm -rf {remote}')
    print('cleared', remote)
    sys.exit(0)

status, data = c.execute(f'ls {remote}/*.gcda 2>/dev/null || true')
names = [line.strip().split('/')[-1] for line in data.decode(errors='replace').splitlines() if line.strip()]
if not names:
    raise SystemExit(f'no .gcda under {remote}; did the run use the generate binary?')
out = ROOT / 'build/daytona/pgo' / f'training-{a.course}'
out.mkdir(parents=True, exist_ok=True)
for name in names:
    c.download(f'{remote}/{name}', out / name)
print(a.course, len(names), 'files', sum((out / n).stat().st_size for n in names), 'bytes')
