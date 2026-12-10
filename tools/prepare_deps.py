"""Third-party sources for entry_carplay, checked against fixed versions, into deps/.

SPDX-License-Identifier: GPL-3.0-only
Copyright (C) 2026 DeathWalkeR (after scripts/build_all.py and scripts/carplay_deps.py of JayJay3071/nbt-android-auto,
Copyright (C) 2026 Valentin Radu and the NBT Android Auto contributors)

  lwIP 2.2.1 (BSD-3-Clause), tag STABLE-2_2_1_RELEASE, commit 77dcd25a72509eb83f72b033d219b1d40cd8eb95
  Monocypher 4.0.2 (BSD-2-Clause or CC0-1.0), tag 4.0.2, commit 0d85f98c9d9b0227e42cf795cb527dff372b40a4
  Mbed TLS 3.6.7 (Apache-2.0 or GPL-2.0-or-later), release archive, SHA-256 a7e8bcbe...11f6, with the two x509.c
  patches of nbt-android-auto (legacy UTCTime offsets; an empty Name is no name: the CarPlay pair record) and the
  assembler / x86-only options turned off, as there.
"""
import hashlib
import re
import subprocess
import sys
import tarfile
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEPS = ROOT / "deps"
sys.path.insert(0, str(Path(__file__).resolve().parent))
from mbedtls_legacy_time import patch_x509  # noqa: E402
from mbedtls_empty_name import patch_x509_empty_name  # noqa: E402

GIT_DEPS = [
    ("lwip", "STABLE-2_2_1_RELEASE", "77dcd25a72509eb83f72b033d219b1d40cd8eb95", "https://github.com/lwip-tcpip/lwip.git"),
    ("monocypher", "4.0.2", "0d85f98c9d9b0227e42cf795cb527dff372b40a4", "https://github.com/LoupVaillant/Monocypher.git"),
]
MBEDTLS_VERSION = "3.6.7"
MBEDTLS_SHA256 = "a7e8bcbec0e6f761b4af24f25677626b35f762f68eef79c08677a363212d11f6"
MBEDTLS_URL = ("https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-%s/mbedtls-%s.tar.bz2"
               % (MBEDTLS_VERSION, MBEDTLS_VERSION))
MBEDTLS_DISABLED = ["MBEDTLS_AESNI_C", "MBEDTLS_HAVE_ASM", "MBEDTLS_PADLOCK_C"]


def git_dep(name, tag, commit, url):
    path = DEPS / name
    if not path.exists():
        subprocess.run(["git", "-c", "core.autocrlf=false", "-c", "advice.detachedHead=false", "clone", "-q",
                        "--depth", "1", "--branch", tag, url, str(path)], check=True)
    head = subprocess.run(["git", "-C", str(path), "rev-parse", "HEAD"], stdout=subprocess.PIPE,
                          check=True).stdout.decode().strip()
    if head != commit:
        raise SystemExit("%s must be at %s (%s), it is at %s" % (path, tag, commit, head))
    if subprocess.run(["git", "-C", str(path), "status", "--porcelain"], stdout=subprocess.PIPE,
                      check=True).stdout.strip():
        raise SystemExit("%s has local changes" % path)


def mbedtls():
    cache = DEPS / ("mbedtls-%s.tar.bz2" % MBEDTLS_VERSION)
    out = DEPS / ("mbedtls-%s" % MBEDTLS_VERSION)
    if not cache.exists():
        urllib.request.urlretrieve(MBEDTLS_URL, cache)
    if hashlib.sha256(cache.read_bytes()).hexdigest() != MBEDTLS_SHA256:
        raise SystemExit("Mbed TLS archive: SHA-256 mismatch (%s)" % cache)
    if out.exists():
        return
    top = "mbedtls-" + MBEDTLS_VERSION
    with tarfile.open(cache) as source:
        for item in source:
            path = Path(item.name)
            if path.is_absolute() or ".." in path.parts or path.parts[0] != top:
                raise SystemExit("Mbed TLS archive: unexpected path " + item.name)
            if not item.isfile():
                continue
            data = source.extractfile(item).read()
            if item.name == top + "/library/x509.c":
                data = patch_x509_empty_name(patch_x509(data.decode())).encode()
            if item.name.endswith("/include/mbedtls/mbedtls_config.h"):
                config = data.decode()
                for option in MBEDTLS_DISABLED:
                    config, count = re.subn(r"^#define " + option + r"\s*$", "/* entry_carplay: disabled " + option
                                            + " */", config, flags=re.M)
                    if count != 1:
                        raise SystemExit("Mbed TLS config: expected exactly one " + option)
                data = config.encode()
            target = DEPS / item.name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
            target.chmod(0o755 if item.mode & 0o100 else 0o644)


def main():
    DEPS.mkdir(exist_ok=True)
    for dep in GIT_DEPS:
        git_dep(*dep)
    mbedtls()
    print("deps ready in", DEPS)


if __name__ == "__main__":
    main()
