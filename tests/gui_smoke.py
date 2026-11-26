"""Run a real wx GUI using isolated data, then verify its smoke report.

Usage: python tests/gui_smoke.py EXECUTABLE ROM_DIRECTORY OUTPUT_DIRECTORY
Requires a desktop (or run under xvfb-run on Linux). No ROMs are downloaded.
"""
import pathlib
import subprocess
import sys

exe, roms, output = (pathlib.Path(p).resolve() for p in sys.argv[1:4])
extra = sys.argv[4:]
output.mkdir(parents=True, exist_ok=True)
# SYS 49152: turn border red, then loop. Exercises startup BASIC readiness,
# command-line quoting, spaces and UTF-8 paths without a copyrighted game.
prg = output / "startup Ω test.prg"
prg.write_bytes(bytes.fromhex("00 c0 a9 02 8d 20 d0 4c 05 c0"))
for name, startup in (("boot", []), ("startup", [str(prg)])):
    data = output / name
    data.mkdir(exist_ok=True)
    prefix = data / "smoke"
    with (data / "process.log").open("w") as log:
        result = subprocess.run([str(exe), "--rom-dir", str(roms), "--data-dir", str(data),
                                 "--smoke", str(prefix), "--silent", *extra, *startup], timeout=90, stdout=log, stderr=log)
    report = prefix.with_suffix(".txt")
    if result.returncode or not report.exists() or not report.read_text().startswith("PASS"):
        raise SystemExit(f"FAIL {name}: exit={result.returncode}")
    print(name, report.read_text().strip())
