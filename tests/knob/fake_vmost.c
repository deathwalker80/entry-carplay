/* a fake libvmostclient.so.1 for the host test: the messages come from a pipe (test_knob_live.c writes them), every
 * call is logged; it aborts on a second disconnection, as the head unit's library does */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
typedef void (*cb_t)(void*, void*);
static cb_t g_cb;
static void* g_user;
static int g_pipe[2] = {-1, -1};
int connected;
int fake_sends, fake_registers, fake_deregisters, fake_disconnects;
uint16_t fake_last_fkt[16];
uint16_t fake_fkt[512];          /* every send's function, and its first 4 data bytes */
unsigned char fake_data[512][4];
int fake_owner_regs, fake_owner_deregs, fake_owner_fb, fake_owner_inst;
int vmostConnect(cb_t cb, void* user, int flags)
{
    (void)flags;
    g_cb = cb;
    g_user = user;
    fake_sends = fake_registers = fake_deregisters = fake_disconnects = 0;
    fake_owner_regs = fake_owner_deregs = 0;
    if (pipe(g_pipe))
        return 1;
    connected = 1;
    return 0;
}
int vmostFblockShadowRegister(uint8_t fb, uint8_t inst) { (void)fb; (void)inst; ++fake_registers; return connected ? 0 : 26; }
int vmostFblockShadowDeregister(uint8_t fb, uint8_t inst) { (void)fb; (void)inst; ++fake_deregisters; return connected ? 0 : 26; }
int vmostFileDescriptorGet(int* fd) { *fd = g_pipe[0]; return 0; }
int vmostFblockRegister(uint8_t fb, uint8_t inst) { fake_owner_fb = fb; fake_owner_inst = inst; ++fake_owner_regs; return connected ? 0 : 26; }
int vmostFblockDeregister(uint8_t fb, uint8_t inst) { (void)fb; (void)inst; ++fake_owner_deregs; return connected ? 0 : 26; }
int vmostMostMsgSend(void* m)
{
    uint16_t f;
    memcpy(&f, (char*)m + 4, 2);
    if (fake_sends < 16)
        fake_last_fkt[fake_sends] = f;
    if (fake_sends < 512) {
        const unsigned char* d;
        uint16_t n;
        memcpy(&d, (char*)m + 16, sizeof(d));
        memcpy(&n, (char*)m + 12, 2);
        fake_fkt[fake_sends] = f;
        memset(fake_data[fake_sends], 0, 4);
        memcpy(fake_data[fake_sends], d, n < 4 ? n : 4);
    }
    ++fake_sends;
    return connected ? 0 : 26;
}
int vmostDisconnect(void)
{
    if (++fake_disconnects > 1)
        abort();
    connected = 0;
    return 0;
}
/* one message from the pipe: [fblock][inst][fkt lo][fkt hi][op][len][data...] */
int vmostProcessMessages(void)
{
    unsigned char h[6], d[64], msg[24];
    uint16_t fkt, len;
    uint32_t op;
    unsigned char* dp = d;
    if (read(g_pipe[0], h, 6) != 6)
        return 26;
    if (h[5] && read(g_pipe[0], d, h[5]) != h[5])
        return 26;
    memset(msg, 0, sizeof(msg));
    msg[2] = h[0];
    msg[3] = h[1];
    fkt = (uint16_t)(h[2] | (h[3] << 8));
    op = h[4];
    len = h[5];
    memcpy(msg + 4, &fkt, 2);
    memcpy(msg + 8, &op, 4);
    memcpy(msg + 12, &len, 2);
    memcpy(msg + 16, &dp, sizeof(dp));
    g_cb(msg, g_user);
    return 0;
}
int fake_write_fd(void) { return g_pipe[1]; }
