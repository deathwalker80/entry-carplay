#!/bin/sh
# The supervisor's own functions under BusyBox sh: keep_log (3 sessions, or 1 with logs-one) and copy_logs (the first
# USB stick mounted writable under /media; nostick; the result for the menu). /proc/mounts replaced by a file.
set -e
cd "$(dirname "$0")"
T=$(mktemp -d /tmp/cp-sup-XXXXXX)
STICK=/media/cp-test-stick-$$
mkdir -p $T/V/logs $T/R $STICK
python3 -I extract.py ../../install/entry-carplay-supervisor $T/funcs.sh $T/mounts $T/usb
cat > $T/test.sh <<EOT
V=$T/V
R=$T/R
. $T/funcs.sh
fail() { echo "FAIL: \$*"; exit 1; }
for i in 1 2 3 4; do
    echo "session \$i" > \$R/session-\$i.log
    L=\$R/session-\$i.log
    keep_log \$L
done
[ "\$(cat \$V/logs/session-1.log)" = "session 4" ] && [ "\$(cat \$V/logs/session-3.log)" = "session 2" ] || fail "3 sessions kept"
touch \$V/logs-one
L=\$R/session-4.log
keep_log \$L
[ -f \$V/logs/session-1.log ] && [ ! -f \$V/logs/session-2.log ] && [ ! -f \$V/logs/session-3.log ] || fail "logs-one: the last only"
echo "/dev/mmcblk0p5 /media/wicome ext4 rw,relatime 0 0" > $T/mounts
copy_logs
[ "\$(cat \$R/copy-result)" = nostick ] || fail "no stick: \$(cat \$R/copy-result)"
echo "/dev/sda1 $STICK vfat ro,relatime 0 0" >> $T/mounts
copy_logs
[ "\$(cat \$R/copy-result)" = nostick ] || fail "read-only stick skipped"
echo "/dev/sdb1 $STICK vfat rw,relatime,fmask=0022 0 0" >> $T/mounts
echo "started" > \$R/supervisor.log
copy_logs
set -- \$(cat \$R/copy-result)
[ "\$1" = ok ] && [ "\$2" = 6 ] || fail "copied: \$(cat \$R/copy-result)"
[ -f "\$3/kept-session-1.log" ] && [ -f "\$3/session-4.log" ] && [ -f "\$3/supervisor.log" ] || fail "files on the stick"
grep -q "copy of the logs: ok 6" \$R/supervisor.log || fail "logged"
screen_coding; [ -z "\$CID" ] || fail "no screen-coding: no --cid"
echo "size=3 res=2 ar=22 mini=1 full=1" > \$V/screen-coding; screen_coding
[ "\$CID" = "size=3 res=2 ar=22 mini=1 full=1" ] || fail "screen-coding read: \$CID"
printf 'size=1 res=1 ar=15 mini=0 full=0' > \$V/screen-coding; screen_coding
[ "\$CID" = "size=1 res=1 ar=15 mini=0 full=0" ] || fail "screen-coding without a newline: \$CID"
echo "size=0 res=0 ar=0 mini=0 full=0" > \$V/screen-coding; screen_coding
[ "\$CID" = "size=0 res=0 ar=0 mini=0 full=0" ] || fail "screen-coding, nothing read: \$CID"
set -- \${CID:+--cid "\$CID"}
[ \$# = 2 ] && [ "\$1" = --cid ] && [ "\$2" = "size=0 res=0 ar=0 mini=0 full=0" ] || fail "--cid and its line as two arguments: \$#"
CID=; set -- \${CID:+--cid "\$CID"}; [ \$# = 0 ] || fail "no coding: no --cid"
for bad in "size=3 res=2 ar=16 mini=1 full=1" "size=5 res=2 ar=22 mini=1 full=1" "size=3 res=2 ar=22 mini=1 full=1; reboot" \
    "size=3 res=2 ar=22 mini=1" "size=3  res=2 ar=22 mini=1 full=1" "x" ""; do
    echo "\$bad" > \$V/screen-coding; screen_coding; [ -z "\$CID" ] || fail "screen-coding '\$bad' used: \$CID"
done
printf 'size=3 res=2 ar=22 mini=1 full=1\nsize=1 res=1 ar=15 mini=0 full=0\n' > \$V/screen-coding; screen_coding
[ "\$CID" = "size=3 res=2 ar=22 mini=1 full=1" ] || fail "screen-coding: the first line only: \$CID"
# the HUD arrows: run only with the file hud and the program there; 5 short runs in a row: left off; its log copied
D=$T/D; HUD=\$D/entryevo-guidance-forwarder; HUDLOG=$T/hud.log
mkdir -p \$D
printf '#!/bin/sh\\necho run >> $T/hud-runs\\nexit 3\\n' > \$HUD
chmod 755 \$HUD
hud_keeper
[ ! -f $T/hud-runs ] || fail "HUD program run without the file hud"
touch \$V/hud
hud_keeper
[ "\$(grep -c run $T/hud-runs)" = 5 ] || fail "HUD program: 5 short runs, then off: \$(grep -c run $T/hud-runs)"
grep -q "HUD arrows: ended 5 times in a row within 60 s (last exit 3)" \$R/supervisor.log || fail "HUD: left off logged"
chmod 644 \$HUD; rm -f $T/hud-runs
hud_keeper
[ ! -f $T/hud-runs ] || fail "HUD program run while not executable"
echo "forwarder log" > \$HUDLOG
copy_logs
set -- \$(cat \$R/copy-result)
[ "\$1" = ok ] && [ -f "\$3/hud.log" ] || fail "HUD log copied: \$(cat \$R/copy-result)"
# the iPhone among the USB entries (interfaces have no idVendor; no newline at the end of one id)
mkdir -p $T/usb/1-0:1.0 $T/usb/usb1 $T/usb/1-1
echo 1d6b > \$T/fakeid; cp \$T/fakeid $T/usb/usb1/idVendor
iphone >/dev/null 2>&1 && fail "iPhone found without one"
printf 05ac > $T/usb/1-1/idVendor
[ "\$(iphone 2>&1)" = "$T/usb/1-1" ] || fail "iPhone: \$(iphone 2>&1)"
echo "SUPERVISOR TEST OK"
EOT
busybox sh $T/test.sh
rc=$?
rm -rf $T $STICK
exit $rc
