#!/usr/bin/env python3
"""The release archive of entry_carplay for the EntryEvo: entry-carplay-VERSION-armhf.tar, one top folder with the
files at the paths they take on the head unit, MD5SUMS of those files, VERSION, the licence and the notices; and its
.sha256. Fixed dates, owner root, sorted: the same inputs give the same archive. Entry Plus installs from it.

Usage: package_release.py VERSION [OUT_DIR]   (after `make && make check`)
"""
import hashlib
import io
import os
import sys
import tarfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FIXED = 1796860800  # 2026-12-10 00:00 UTC

PAYLOAD = [
    # (path in the archive and on the head unit, source, mode)
    ("opt/entry-carplay/entry_carplay", "build/arm/entry_carplay", 0o755),
    ("opt/entry-carplay/entry-carplay-supervisor", "install/entry-carplay-supervisor", 0o755),
    ("etc/systemd/system/entry-carplay.service", "install/entry-carplay.service", 0o644),
]
EXTRAS = [("LICENSE-GPL-3.0.txt", "LICENSE-GPL-3.0.txt"), ("NOTICE.md", "NOTICE.md")]


def main():
    version = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "dist")
    os.makedirs(out, exist_ok=True)
    top = "entry-carplay-" + version
    files = {}
    for path, src, mode in PAYLOAD:
        files[path] = (open(os.path.join(ROOT, src), "rb").read(), mode)
    if files["opt/entry-carplay/entry_carplay"][0][:4] != b"\x7fELF":
        sys.exit("build/arm/entry_carplay is not an ELF program: run make first")
    sums = "".join(hashlib.md5(files[p][0]).hexdigest() + "  " + p + "\n" for p in sorted(files))
    files["MD5SUMS"] = (sums.encode(), 0o644)
    files["VERSION"] = ((version + "\n").encode(), 0o644)
    for name, src in EXTRAS:
        files[name] = (open(os.path.join(ROOT, src), "rb").read(), 0o644)
    dirs = sorted({top} | {top + "/" + p.rsplit("/", i)[0] for p in files for i in range(1, p.count("/") + 1)})
    name = os.path.join(out, top + "-armhf.tar")
    with tarfile.open(name, "w", format=tarfile.USTAR_FORMAT) as t:
        for d in dirs:
            i = tarfile.TarInfo(d + "/")
            i.type, i.mode, i.mtime, i.uname, i.gname = tarfile.DIRTYPE, 0o755, FIXED, "root", "root"
            t.addfile(i)
        for p in sorted(files):
            data, mode = files[p]
            i = tarfile.TarInfo(top + "/" + p)
            i.size, i.mode, i.mtime, i.uname, i.gname = len(data), mode, FIXED, "root", "root"
            t.addfile(i, io.BytesIO(data))
    sha = hashlib.sha256(open(name, "rb").read()).hexdigest()
    with open(name + ".sha256", "w") as f:
        f.write(sha + "  " + os.path.basename(name) + "\n")
    print(name, sha)


if __name__ == "__main__":
    main()
