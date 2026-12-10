/* entry_carplay: the iPhone on the head unit's USB port (Linux usbfs).
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Valentin Radu (the QNX version: interface and logic)
 * Copyright (C) 2026 DeathWalkeR (Linux usbfs version for the BMW EntryNav2 / EntryEvo)
 *
 * Same functions as the QNX cp_usb.h of nbt_carplay, so the other parts are unchanged.
 */
#ifndef ENTRY_CARPLAY_USB_H
#define ENTRY_CARPLAY_USB_H

#include <pthread.h>
#include <linux/usbdevice_fs.h>

/* one pipe (endpoint) with its own transfer, buffer and completion (one thread at a time per pipe) */
struct usb_pipe {
    unsigned char ep;       /* endpoint address */
    unsigned char* buf;
    unsigned size;          /* the largest transfer asked of this pipe */
    int in, interrupt;
    pthread_mutex_t m;
    pthread_cond_t c;
    int done;
    int pending;            /* a transfer is with the kernel (a read that timed out here stays there for the next call) */
    unsigned status, actual;
    struct usbdevfs_urb* urb;   /* its own allocation (the structure ends in a flexible array) */
    int ready;              /* opened */
    long long late_since;   /* a send that timed out and was left with the kernel (not discarded): since when */
    unsigned refused;       /* transfers the kernel refused (logged: the first 5) */
};

struct usb {
    int fd;                 /* /dev/bus/usb/BBB/DDD */
    unsigned busnum, devnum;
    char sysfs[300];        /* /sys/bus/usb/devices/<port> */
    struct usb_pipe mux_in, mux_out, ncm_in, ncm_out, ncm_int;
    unsigned cfg, mux_ifc, ncm_ctrl, ncm_data, ncm_alt;
    unsigned ntb_in;        /* the largest NTB the iPhone sends us (our read size) */
    int have_int;           /* ncm_int: the NCM function's notifications */
    unsigned char mac[6];
    int have_mac;
    unsigned claimed;       /* bit mask of the interfaces we claimed */
    unsigned first_cfg;     /* the configuration active when the iPhone was opened: put back at the close */
};

/* the iPhone in its CarPlay configuration, pipes open */
int usb_open(struct usb* u, unsigned wait_s);
/* only list the Apple device, its configurations and drivers: no request, no claim, no change */
int usb_scan(unsigned wait_s);
/* one transfer (the status in p->status): out = data sent; in = up to n bytes into data; *actual: bytes moved.
 * 0 = done, ETIMEDOUT, other */
int usb_xfer(struct usb_pipe* p, void* data, unsigned n, unsigned ms, unsigned* actual);
int usb_gone(void);                             /* the iPhone was unplugged */
void usb_close(struct usb* u);

#endif
