"""The supervisor's log, keep_log, screen_coding, copy_result, copy_logs and hud_keeper functions, /proc/mounts replaced
by a test file, hud_keeper's 10 s pause by none."""
import re, sys

src, out, mounts, usb = sys.argv[1:5]
text = open(src).read()
funcs = []
for name in ("log", "keep_log", "screen_coding", "copy_result", "copy_logs", "hud_keeper", "iphone"):
    m = re.search(r"^%s\(\) \{.*?^\}\n" % name, text, re.S | re.M)
    if not m:
        sys.exit("no function " + name)
    f = m.group(0)
    if name == "hud_keeper":
        assert f.count("sleep 10\n") == 1
        f = f.replace("sleep 10\n", "sleep 0\n")
    funcs.append(f)
body = "\n".join(funcs)
assert body.count("</proc/mounts") == 1
assert body.count("/sys/bus/usb/devices") == 1
open(out, "w").write(body.replace("</proc/mounts", "<" + mounts).replace("/sys/bus/usb/devices", usb))
