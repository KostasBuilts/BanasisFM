# PlatformIO pre-script: gzip web/index.html so it can be embedded in the firmware.
import gzip
import os

Import("env")  # noqa: F821 (provided by PlatformIO)

src = os.path.join(env["PROJECT_DIR"], "web", "index.html")
dst = os.path.join(env["PROJECT_DIR"], ".pio", "ui", "index.html.gz")
os.makedirs(os.path.dirname(dst), exist_ok=True)
with open(src, "rb") as f:
    data = f.read()
# mtime=0 keeps the output identical for identical input, so it doesn't force relinks.
with open(dst, "wb") as f:
    f.write(gzip.compress(data, compresslevel=9, mtime=0))
