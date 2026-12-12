"""GET /info from the host build of cp_airplay.c, with and without the sound (NO_AUDIO = --no-audio)."""
import os, plistlib, socket, subprocess, sys, tempfile, time

FEATURES = 0x615653aee2
FEATURES_AUDIO = 0x10004540a00
fails = 0

def check(ok, what):
    global fails
    print(("  ok    " if ok else "  FAIL  ") + what)
    fails += 0 if ok else 1

def info(no_audio):
    tmp = tempfile.mkdtemp()
    env = dict(os.environ)
    if no_audio:
        env["NO_AUDIO"] = "1"
    p = subprocess.Popen([sys.argv[1], tmp + "/state", tmp + "/dump", "/dev/null", tmp + "/audio"], env=env,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    try:
        for _ in range(50):
            try:
                s = socket.create_connection(("127.0.0.1", 7000), 1)
                break
            except OSError:
                time.sleep(0.1)
        s.sendall(b"GET /info RTSP/1.0\r\nCSeq: 1\r\n\r\n")
        data = b""
        s.settimeout(3)
        while b"\r\n\r\n" not in data:
            data += s.recv(4096)
        head, body = data.split(b"\r\n\r\n", 1)
        n = int([l.split(b":")[1] for l in head.split(b"\r\n") if l.lower().startswith(b"content-length")][0])
        while len(body) < n:
            body += s.recv(4096)
        s.close()
    finally:
        p.terminate()
        out = p.communicate(timeout=5)[0].decode(errors="replace")
    return plistlib.loads(body), out

d, out = info(False)
check(d["features"] == FEATURES and "audioFormats" in d and "audioLatencies" in d,
      "sound offered: features %#x, audioFormats and audioLatencies" % d["features"])
check("no CarPlay audio offered" not in out, "sound offered: no Bluetooth line in the log")
d, out = info(True)
check(d["features"] == FEATURES & ~FEATURES_AUDIO and "audioFormats" not in d and "audioLatencies" not in d,
      "--no-audio: features %#x without the audio bits, no audioFormats or audioLatencies" % d["features"])
check("the iPhone keeps its sound on Bluetooth" in out, "--no-audio: said in the log")
check(d["displays"] and d["modes"], "--no-audio: displays and modes still there")
print("INFO TEST OK" if not fails else "INFO TEST FAILED (%d)" % fails)
sys.exit(1 if fails else 0)
