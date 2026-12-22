#!/bin/sh
# Host test of cp_display_evo.c: ARM build run under qemu-arm-static with fake car libraries (fake_xsv.c) and a fake
# LayerManagerControl (state in /tmp/fakeivi). Run as root in a throw-away container: it installs the fake
# LayerManagerControl as /usr/bin/LayerManagerControl and may write /etc/wayland/compositor.conf.
set -e
cd "$(dirname "$0")"
Z="python3 -m ziglang cc -target arm-linux-gnueabihf.2.15"
mkdir -p lib
$Z -shared -fPIC -DXSV fake_xsv.c -o lib/libxsvideo.so.4
$Z -shared -fPIC -DDRM fake_xsv.c -o lib/libdrm.so.2
$Z -shared -fPIC -DOMAP fake_xsv.c -o lib/libdrm_omap.so.1
$Z -O2 -Wall -Wextra -std=gnu99 -D_GNU_SOURCE -I../../src -I../../src/lwip_port -I../../deps/lwip/src/include \
    -I../../deps/mbedtls-3.6.7/include test_display.c ../../src/cp_display_evo.c -ldl -pthread -o test_display
cp LayerManagerControl /usr/bin/LayerManagerControl
R="qemu-arm-static -L /usr/arm-linux-gnueabihf -E LD_LIBRARY_PATH=$PWD/lib"
fail=0
check() { if [ "$1" = 0 ]; then echo "ok  : $2"; else echo "FAIL: $2"; fail=1; fi; }
fresh() { rm -rf /tmp/fakeivi; mkdir -p /tmp/fakeivi; }
fresh; $R ./test_display 90 > out.txt 2>&1
grep -q "90 pictures sent, 90 given back" out.txt; check $? "90 pictures through the decoder, all buffers given back"
[ "$(cat /tmp/fakeivi/order)" = "0 4000" ]; check $? "render order restored"
grep -q "set surface 2126512129 destination region 0 0 800 480" /tmp/fakeivi/calls.log; check $? "the picture on the whole screen"
fresh; echo "1280 480" > /tmp/fakeivi/size; $R -E MARGIN=50 -E WIDTH=1180 ./test_display 30 > out.txt 2>&1
grep -q "set surface 2126512129 destination region 50 0 1180 480" /tmp/fakeivi/calls.log; check $? "MINI 8.8 inch: the picture inside the round bezel, 1180 from 50 (the factory's)"
fresh; $R -E MARGIN=44 -E WIDTH=711 ./test_display 30 > out.txt 2>&1
grep -q "set surface 2126512129 destination region 44 0 711 480" /tmp/fakeivi/calls.log; check $? "MINI 6.5 inch: 711 from 44, 45 left out on the right (the factory's)"
fresh; $R -E MARGIN=44 -E WIDTH=800 ./test_display 10 > out.txt 2>&1
grep -q "set surface 2126512129 destination region 0 0 800 480" /tmp/fakeivi/calls.log; check $? "a margin with a picture too wide for the screen: the whole screen"
fresh; $R -E FAKE_NO_EVENTS=1 ./test_display 40 > out.txt 2>&1
grep -q "40 pictures sent" out.txt; check $? "no buffer events: the picture goes on"
fresh; echo 0 > /tmp/fakeivi/layervis; ! $R ./test_display 5 > out.txt 2>&1
! grep -q "^set" /tmp/fakeivi/calls.log; check $? "hidden layer: nothing changed"
fresh; touch /tmp/fakeivi/broken; ! $R ./test_display 5 > out.txt 2>&1
! grep -q "^set" /tmp/fakeivi/calls.log; check $? "LayerManagerControl failing: nothing changed"
fresh; touch /tmp/fakeivi/surface_2126512129; ! $R ./test_display 5 > out.txt 2>&1
! grep -q "^set" /tmp/fakeivi/calls.log; check $? "surface id taken: nothing changed"
fresh; mkdir -p /etc/wayland; printf '[ivi-shell]\ngenivi-flip-renderorder=1\n' > /etc/wayland/compositor.conf
$R ./test_display 5 > out.txt 2>&1; rm -f /etc/wayland/compositor.conf
grep -q "render order of layer 0x80000000 -> 2126512129,0,4000" out.txt; check $? "flipped compositor: our surface first"
fresh; $R ./test_display 0 ../../assets/prova-schermo.h264 6 > out.txt 2>&1
grep -q "(7 key) shown in 2 pass" out.txt; check $? "--show: the test clip cut into pictures (4 key frames per pass)"
fresh; ! qemu-arm-static -L /usr/arm-linux-gnueabihf ./test_display 5 > out.txt 2>&1
grep -q "libxsvideo missing" out.txt; check $? "no car libraries: refused, nothing done"
# the screen's size, read only: 6.5, 8.8 and 10.25 inch; a size out of range or LayerManagerControl failing: none
fresh; $R ./test_display size > out.txt 2>&1
grep -q "TEST: screen 800x480" out.txt && ! grep -q "^set" /tmp/fakeivi/calls.log; check $? "screen size 800x480 read, nothing changed"
fresh; echo "1280 480" > /tmp/fakeivi/size; $R ./test_display size > out.txt 2>&1
grep -q "TEST: screen 1280x480" out.txt; check $? "screen size 1280x480 (8.8 inch)"
fresh; echo "1440 540" > /tmp/fakeivi/size; $R ./test_display size > out.txt 2>&1
grep -q "TEST: screen 1440x540" out.txt; check $? "screen size 1440x540 (10.25 inch)"
fresh; echo "4000 480" > /tmp/fakeivi/size; ! $R ./test_display size > out.txt 2>&1
grep -q "TEST: no size" out.txt; check $? "a size out of range: none"
fresh; touch /tmp/fakeivi/broken; ! $R ./test_display size > out.txt 2>&1
grep -q "TEST: no size" out.txt; check $? "LayerManagerControl failing: no size"
# the session's way (a helper process fed through a pipe): built for this PC, qemu-arm cannot start a second ARM program
mkdir -p libn
cc -shared -fPIC -DXSV fake_xsv.c -o libn/libxsvideo.so.4
cc -shared -fPIC -DDRM fake_xsv.c -o libn/libdrm.so.2
cc -shared -fPIC -DOMAP fake_xsv.c -o libn/libdrm_omap.so.1
cc -O2 -Wall -Wextra -std=gnu99 -D_GNU_SOURCE -I../../src -I../../src/lwip_port -I../../deps/lwip/src/include \
    -I../../deps/mbedtls-3.6.7/include test_display.c ../../src/cp_display_evo.c -ldl -pthread -o test_display_native
fresh; LD_LIBRARY_PATH=$PWD/libn ./test_display_native pipe 60 > out.txt 2>&1
grep -q "helper process [0-9]* started" out.txt && grep -q "helper: 60 pictures read" out.txt \
    && grep -q "60 pictures sent, 60 given back" out.txt; check $? "session: 60 pictures through the helper process, all given back"
[ "$(cat /tmp/fakeivi/order)" = "0 4000" ]; check $? "helper: render order restored"
grep -q "set surface 2126512129 destination region 0 0 800 480" /tmp/fakeivi/calls.log; check $? "helper, BMW: the whole screen"
fresh; MARGIN=44 WIDTH=711 LD_LIBRARY_PATH=$PWD/libn ./test_display_native pipe 30 > out.txt 2>&1
grep -q "TEST: helper 711x480 from 44" out.txt && grep -q "set surface 2126512129 destination region 44 0 711 480" /tmp/fakeivi/calls.log
check $? "helper, MINI 6.5 inch: the left edge passed on, 711 from 44 (the session's way)"
fresh; FAKE_ABORT=10 LD_LIBRARY_PATH=$PWD/libn ./test_display_native pipe 20 > out.txt 2>&1
grep -q "TEST: the decoder gave up" out.txt && grep -q "TEST: done" out.txt \
    && [ "$(grep -c "the picture is on the screen" out.txt)" = 2 ] && [ "$(cat /tmp/fakeivi/order)" = "0 4000" ]
check $? "the decoder gives up (event 7): the helper ends, a second one shows the picture, render order restored"
[ $fail = 0 ] && echo "DISPLAY TEST OK"
exit $fail
