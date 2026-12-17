#!/bin/sh
# The supervisor's own functions under BusyBox sh: keep_log (3 sessions, or 1 with logs-one) and copy_logs (the first
# USB stick mounted writable under /media; nostick; the result for the menu). /proc/mounts replaced by a file.
set -e
cd "$(dirname "$0")"
T=$(mktemp -d /tmp/cp-sup-XXXXXX)
STICK=/media/cp-test-stick-$$
mkdir -p $T/V/logs $T/R $STICK
python3 -I extract.py ../../install/entry-carplay-supervisor $T/funcs.sh $T/mounts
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
screen_mm; [ -z "\$MM" ] || fail "no screen-mm: no --mm"
echo "142 80" > \$V/screen-mm; screen_mm; [ "\$MM" = "--mm 142 80" ] || fail "screen-mm 142 80: \$MM"
printf '209 78\n' > \$V/screen-mm; screen_mm; [ "\$MM" = "--mm 209 78" ] || fail "screen-mm with a newline: \$MM"
for bad in "142" "142 8" "1420 80" "a b" "142 80; reboot" "-1 80" "19 80" "142 401"; do
    echo "\$bad" > \$V/screen-mm; screen_mm; [ -z "\$MM" ] || fail "screen-mm '\$bad' used: \$MM"
done
echo "SUPERVISOR TEST OK"
EOT
busybox sh $T/test.sh
rc=$?
rm -rf $T $STICK
exit $rc
