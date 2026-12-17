"""The supervisor's log, keep_log, copy_result and copy_logs functions, /proc/mounts replaced by a test file."""
import re, sys

src, out, mounts = sys.argv[1:4]
text = open(src).read()
funcs = []
for name in ("log", "keep_log", "screen_coding", "copy_result", "copy_logs"):
    m = re.search(r"^%s\(\) \{.*?^\}\n" % name, text, re.S | re.M)
    if not m:
        sys.exit("no function " + name)
    funcs.append(m.group(0))
body = "\n".join(funcs)
assert body.count("</proc/mounts") == 1
open(out, "w").write(body.replace("</proc/mounts", "<" + mounts))
