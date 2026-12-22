/* fake car libraries for the host test of cp_display_evo.c (ARM, under qemu): libxsvideo.so.4, libdrm.so.2,
 * libdrm_omap.so.1. The "surface" appears as a file the fake LayerManagerControl reads; every decoded buffer is given
 * back at once with event 9 (unless FAKE_NO_EVENTS is set). */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static int p[2] = {-1, -1};
static uint32_t sid;
static unsigned long frames;
#ifdef XSV
void* xsv_open(int type, uint32_t id, const char* t)
{
    char f[64];
    FILE* o;
    if (type != 1) return 0;
    sid = id;
    pipe(p);
    snprintf(f, sizeof f, "/tmp/fakeivi/surface_%u", id);
    o = fopen(f, "w");
    if (o) { fprintf(o, "%s\n", t); fclose(o); }
    fprintf(stderr, "[fake] xsv_open %u %s\n", id, t);
    return &sid;
}
void xsv_close(void* h) { char f[64]; (void)h; snprintf(f, sizeof f, "/tmp/fakeivi/surface_%u", sid); unlink(f); fprintf(stderr, "[fake] xsv_close after %lu frames\n", frames); }
int xsv_configure_stream(void* h, uint32_t w, uint32_t hh, float fps) { (void)h; fprintf(stderr, "[fake] configure %ux%u %.1f\n", w, hh, fps); return fps > 29.9f && fps < 30.1f ? 0 : -1; }
int xsv_set_output_dimension(void* h, uint32_t w, uint32_t hh) { (void)h; (void)w; (void)hh; return 0; }
int xsv_enable_frame_events(void* h) { (void)h; return 0; }
int xsv_update(void* h) { (void)h; return 0; }
int xsv_start(void* h) { int ev[5] = {1, 0, 0, 0, 0}; (void)h; write(p[1], ev, sizeof ev); return 0; }
int xsv_stop(void* h) { (void)h; return 0; }
int xsv_decode_video_frame(void* h, int fd, uint32_t n)
{
    int ev[5] = {9, fd, 0, 0, 0};
    (void)h;
    if (n < 5) return -1;
    ++frames;
    if (getenv("FAKE_ABORT") && frames == (unsigned long)atoi(getenv("FAKE_ABORT"))) { int a[5] = {7, 1, 0, 0, 0}; write(p[1], a, sizeof a); }
    if (!getenv("FAKE_NO_EVENTS")) write(p[1], ev, sizeof ev);
    return 0;
}
int xsv_get_event_queue_fd(void* h) { (void)h; return p[0]; }
int xsv_receive_event(void* h, int* ev, int t) { (void)h; (void)t; return read(p[0], ev, 20) == 20 ? 0 : -1; }
#endif
#ifdef DRM
int drmOpen(const char* n, const char* b) { (void)b; return strcmp(n, "omapdrm") ? -1 : open("/dev/null", O_RDWR); }
void drmClose(int fd) { close(fd); }
#endif
#ifdef OMAP
struct bo { void* m; int fd; };
void* omap_device_new(int fd) { (void)fd; return malloc(1); }
void omap_device_del(void* d) { free(d); }
void* omap_bo_new(void* d, uint32_t size, uint32_t fl) { struct bo* b = malloc(sizeof *b); (void)d; if (fl != 2) return 0; b->m = malloc(size); b->fd = open("/dev/null", O_RDONLY); return b; }
void omap_bo_del(void* x) { struct bo* b = x; free(b->m); free(b); }
int omap_bo_dmabuf(void* x) { return dup(((struct bo*)x)->fd); }
void* omap_bo_map(void* x) { return ((struct bo*)x)->m; }
#endif
