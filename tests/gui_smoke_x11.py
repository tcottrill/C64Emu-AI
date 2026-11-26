"""Run only under a fresh xvfb-run display; supplies real fullscreen management."""
import pathlib
import subprocess
import sys
import time
import os

# WSL also exports WAYLAND_DISPLAY: force GTK onto this isolated X server.
test_env = dict(os.environ, GDK_BACKEND="x11")

with subprocess.Popen(["openbox", "--sm-disable"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL) as wm:
    try:
        time.sleep(1)
        if wm.poll() is not None:
            raise SystemExit("Test window manager did not start")
        result = subprocess.run([sys.executable, str(pathlib.Path(__file__).with_name("gui_smoke.py")), *sys.argv[1:]], env=test_env)
    finally:
        wm.terminate()
        wm.wait(timeout=5)
    raise SystemExit(result.returncode)
