"""Checks that an ARM binary fits the EntryEvo: 32 bit ARM, hard float loader, glibc symbol versions 2.15 at most,
only the system libraries the head unit has.

SPDX-License-Identifier: GPL-3.0-only
Copyright (C) 2026 DeathWalkeR
"""
import re
import subprocess
import sys

ALLOWED_LIBS = {"libc.so.6", "libpthread.so.0", "libdl.so.2", "librt.so.1", "libm.so.6"}


def run(*args):
    return subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=True).stdout.decode()


def main(path):
    header = run("readelf", "-h", path)
    if "ELF32" not in header or "ARM" not in header:
        raise SystemExit("not a 32 bit ARM binary")
    interp = run("readelf", "-l", path)
    if "/lib/ld-linux-armhf.so.3" not in interp:
        raise SystemExit("the loader is not /lib/ld-linux-armhf.so.3 (hard float)")
    versions = sorted({tuple(int(x) for x in v.split(".")) for v in re.findall(r"GLIBC_([0-9.]+)", run("readelf", "-V", path))})
    if versions and versions[-1] > (2, 15):
        raise SystemExit("needs glibc %s (the head unit has 2.15)" % ".".join(map(str, versions[-1])))
    needed = set(re.findall(r"Shared library: \[([^\]]+)\]", run("readelf", "-d", path)))
    extra = needed - ALLOWED_LIBS
    if extra:
        raise SystemExit("needs libraries the head unit may not have: " + ", ".join(sorted(extra)))
    print("OK: ARM 32 bit hard float, glibc up to %s, libraries %s" % (
        ".".join(map(str, versions[-1])) if versions else "-", ", ".join(sorted(needed))))


if __name__ == "__main__":
    main(sys.argv[1])
