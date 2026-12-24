# entry_carplay: wired CarPlay for the BMW EntryNav2 / EntryEvo (port of nbt_carplay).
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 DeathWalkeR
#
#   make deps     third-party sources into deps/ (tools/prepare_deps.py, fixed versions)
#   make          build/arm/entry_carplay for the head unit (ARMv7 hard float, glibc 2.15 symbols at most)
#   make check    ELF and glibc symbol versions of the ARM binary
#   make test     host tests: NCM <-> lwIP, the USB descriptor parsing (no device), the touch, the track title,
#                 the screen's part and mm (cp_panel.c), the chip the unit is using too (cp_acp.c)

ZIG      ?= python3 -m ziglang
TARGET   ?= arm-linux-gnueabihf.2.15
ARM_CC   := $(ZIG) cc -target $(TARGET)
ARM_AR   := $(ZIG) ar
HOST_CC  ?= cc

LW       := deps/lwip/src
MONO     := deps/monocypher/src
TLS      := deps/mbedtls-3.6.7
INC      := -Isrc -Isrc/lwip_port -I$(LW)/include -I$(MONO) -I$(MONO)/optional -I$(TLS)/include

LWIP_SRC := $(LW)/core/init.c $(LW)/core/def.c $(LW)/core/inet_chksum.c $(LW)/core/ip.c $(LW)/core/mem.c \
            $(LW)/core/memp.c $(LW)/core/netif.c $(LW)/core/pbuf.c $(LW)/core/sys.c $(LW)/core/tcp.c \
            $(LW)/core/tcp_in.c $(LW)/core/tcp_out.c $(LW)/core/timeouts.c $(LW)/core/udp.c \
            $(LW)/core/ipv6/ethip6.c $(LW)/core/ipv6/icmp6.c $(LW)/core/ipv6/inet6.c $(LW)/core/ipv6/ip6.c \
            $(LW)/core/ipv6/ip6_addr.c $(LW)/core/ipv6/ip6_frag.c $(LW)/core/ipv6/mld6.c $(LW)/core/ipv6/nd6.c \
            $(LW)/api/api_lib.c $(LW)/api/api_msg.c $(LW)/api/err.c $(LW)/api/netbuf.c $(LW)/api/sockets.c \
            $(LW)/api/tcpip.c $(LW)/netif/ethernet.c $(MONO)/monocypher.c $(MONO)/optional/monocypher-ed25519.c
CP_SRC   := src/entry_carplay.c src/cp_util.c src/cp_acp.c src/cp_usb_linux.c src/cp_lockdown.c src/cp_iap2.c \
            src/cp_ncm.c src/cp_net_lwip.c src/cp_bplist.c src/cp_crypto.c src/cp_airplay.c src/cp_screen.c \
            src/cp_audio.c src/cp_mic.c src/cp_input.c src/cp_display_evo.c src/cp_touch_evo.c src/cp_knob_evo.c src/cp_alsa_evo.c src/cp_alsa_sem.c src/cp_ui.c src/cp_source_evo.c src/cp_resample.c src/cp_panel.c src/cp_volume.c src/cp_volume_wl.c src/lwip_port/sys_arch.c

ARM_OBJ  := $(patsubst %.c,build/arm/obj/%.o,$(notdir $(LWIP_SRC))) $(patsubst %.c,build/arm/obj/cp-%.o,$(notdir $(CP_SRC)))
TLS_LIBS  = build/arm/libmbedtls.a build/arm/libmbedx509.a build/arm/libmbedcrypto.a

.PHONY: all deps check test clean
all: build/arm/entry_carplay

deps:
	python3 -I tools/prepare_deps.py

vpath %.c $(sort $(dir $(LWIP_SRC)))

build/arm/obj/%.o: %.c | build/arm/obj
	$(ARM_CC) -O2 -w -std=gnu99 $(INC) -c $< -o $@

# -MMD -MP: each object also depends on the headers it includes (a changed cp_usb.h left cp_lockdown.o with the old
# struct usb, 0.0.7 / 0.0.8 on the bench: the multiplexor pipe read as endpoint 00, size 0)
build/arm/obj/cp-%.o: src/%.c | build/arm/obj
	$(ARM_CC) -O2 -Wall -Wextra -std=gnu99 -D_GNU_SOURCE -MMD -MP $(INC) -c $< -o $@

build/arm/obj/cp-sys_arch.o: src/lwip_port/sys_arch.c | build/arm/obj
	$(ARM_CC) -O2 -Wall -Wextra -std=gnu99 -D_GNU_SOURCE -MMD -MP $(INC) -c $< -o $@

-include $(wildcard build/arm/obj/*.d)

build/arm/obj:
	mkdir -p $@

$(TLS_LIBS): build/arm/tls.stamp

# one recipe for the three libraries (a stamp: make must not run it once per library)
build/arm/tls.stamp: | build/arm/obj
	rm -rf build/arm/tls && cp -r $(TLS) build/arm/tls
	$(MAKE) -C build/arm/tls/library CC="$(ARM_CC)" AR="$(ARM_AR)" CFLAGS="-O2" libmbedcrypto.a libmbedx509.a libmbedtls.a >build/arm/tls.log 2>&1 || (tail -30 build/arm/tls.log; false)
	cp build/arm/tls/library/libmbedtls.a build/arm/tls/library/libmbedx509.a build/arm/tls/library/libmbedcrypto.a build/arm/
	touch $@

build/arm/entry_carplay: $(ARM_OBJ) $(TLS_LIBS)
	$(ARM_CC) -O2 -pthread $(ARM_OBJ) $(TLS_LIBS) -ldl -lm -o $@.debug
	$(ARM_CC) -O2 -pthread -s $(ARM_OBJ) $(TLS_LIBS) -ldl -lm -o $@

check: build/arm/entry_carplay
	file build/arm/entry_carplay
	python3 -I tools/check_elf.py build/arm/entry_carplay

HOST_TLS = build/host/tls/library
test:
	mkdir -p build/host
	test -d build/host/tls || cp -r $(TLS) build/host/tls
	$(MAKE) -C $(HOST_TLS) CC="$(HOST_CC)" CFLAGS="-O2" libmbedcrypto.a libmbedx509.a libmbedtls.a >build/host/tls.log 2>&1
	$(HOST_CC) -O1 -g -Wall -Wextra -std=gnu99 -D_GNU_SOURCE $(INC) src/test_ncm_host.c src/cp_ncm.c src/cp_net_lwip.c \
	    src/cp_util.c src/lwip_port/sys_arch.c $(filter-out %monocypher.c %monocypher-ed25519.c,$(LWIP_SRC)) \
	    $(HOST_TLS)/libmbedcrypto.a -pthread -o build/host/test_ncm_host
	./build/host/test_ncm_host
	$(HOST_CC) -O1 -g -Wall -Wextra -std=gnu99 -D_GNU_SOURCE $(INC) src/test_usb_desc.c src/cp_util.c \
	    $(HOST_TLS)/libmbedcrypto.a -pthread -o build/host/test_usb_desc
	./build/host/test_usb_desc
	$(HOST_CC) -O1 -g -Wall -Wextra -std=gnu99 -D_GNU_SOURCE $(INC) src/test_touch_host.c src/cp_touch_evo.c -pthread \
	    -o build/host/test_touch_host
	./build/host/test_touch_host
	$(HOST_CC) -O1 -g -Wall -Wextra -std=gnu99 -D_GNU_SOURCE $(INC) src/test_fileinfo_host.c src/cp_source_evo.c -pthread \
	    -o build/host/test_fileinfo_host
	./build/host/test_fileinfo_host
	$(HOST_CC) -O1 -g -Wall -Wextra -std=gnu99 -D_GNU_SOURCE $(INC) src/test_panel_host.c src/cp_panel.c -lm \
	    -o build/host/test_panel_host
	./build/host/test_panel_host
	$(HOST_CC) -O1 -g -Wall -Wextra -std=gnu99 -D_GNU_SOURCE $(INC) src/test_acp_host.c src/cp_acp.c -pthread \
	    -Wl,--wrap=open -Wl,--wrap=close -Wl,--wrap=read -Wl,--wrap=write -Wl,--wrap=ioctl -o build/host/test_acp_host
	./build/host/test_acp_host busy3
	./build/host/test_acp_host always

clean:
	rm -rf build
