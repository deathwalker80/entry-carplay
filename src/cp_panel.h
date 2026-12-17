/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 DeathWalkeR
 *
 * The part of the EntryEvo's screen CarPlay gets and its size in mm, worked out as the unit's own CarPlay program
 * (/opt/app/usr/MediaPlayer/bin/CARPLAY, software 202402191339) does from the car's coding; pure, no I/O.
 */
#ifndef CP_PANEL_H
#define CP_PANEL_H

/* The coding the iDrive plugin reads (hmiapp/cp_coding.hpp), the factory's own codes; 0: not read.
 *   size  3005 DISPLAY_PIP_CONFIG CID_DISPLAY_SIZE  1 6_5, 2 7_0, 3 8_8, 4 10_25
 *   res   3005 DISPLAY_PIP_CONFIG CID_DISPLAY_RES   1 800_480, 2 1280_480, 3 1440_540, 4 1600_600, 5 1920_720
 *   ar    3005 DISPLAY_PIP_CONFIG CID_DISP_AR       15 ratio_1_00, 22 ratio_1_07 (the pixels' width to height)
 *   mini  3004 SYSTEM_EINSTELLUNGEN BAUREIHE        1: F54, F55, F56, F57 or F60 (the round bezel)
 *   full  3000 HMI CARPLAY_FULLSCREEN               1 set, 0 not (logged only: CarPlay always as wide as the
 *                                                   factory's full screen one) */
struct cid_coding {
    int size, res, ar, mini, full;
};

struct panel_plan {
    unsigned left;            /* pixels left out on the left (MINI) */
    unsigned width, height;   /* CarPlay's picture, told to the iPhone */
    int width_mm, height_mm;  /* its size */
    int factory;              /* 1: from the coding, as the factory's; 0: from the table */
    const char* note;         /* why the coding was not used, or 0 */
};

/* "size=S res=R ar=A mini=M full=F", as the plugin writes it: 0 ok, -1 anything else */
int cid_coding_parse(const char* s, struct cid_coding* c);

/* sw x sh: the screen (LayerManagerControl). c: the coding, or 0. mini: the brand coded MINI (the oem file), used
 * without the coding only. mm_w / mm_h > 0: the panel's size given (--mm), used without the coding only. */
void panel_plan_make(const struct cid_coding* c, int mini, unsigned sw, unsigned sh, int mm_w, int mm_h,
                     struct panel_plan* p);

#endif
