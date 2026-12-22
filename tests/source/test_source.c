/* host test of cp_source_evo.c: the car's requests answered as the factory CARPLAY answers them, the routes asked
 * and given back */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "cp.h"

static int fails;
static struct { struct source_msg m; uint8_t d[64]; } sent[128];
static int nsent;
static int refuse_send;
static char keys[16][16];   /* the key lines to CarPlay (knob_key) */
static int nkeys;

void knob_key(const char* line)
{
    if (nkeys < 16)
        snprintf(keys[nkeys++], sizeof(keys[0]), "%s", line);
}

void say(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("      ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

static int fake_send(const struct source_msg* m)
{
    if (nsent < 128) {
        sent[nsent].m = *m;
        memcpy(sent[nsent].d, m->data, m->len);
        sent[nsent].m.data = sent[nsent].d;
        ++nsent;
    }
    return refuse_send;
}

static void check(int ok, const char* what)
{
    printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    fails += !ok;
}

static void in(uint16_t addr, uint8_t fb, uint8_t inst, uint16_t fkt, uint32_t op, const uint8_t* d, uint16_t n, long long now)
{
    struct source_msg m;
    m.addr = addr;
    m.fblock = fb;
    m.inst = inst;
    m.fkt = fkt;
    m.op = op;
    m.len = n;
    m.data = d;
    source_message(&m, now);
}

static int is(int i, uint16_t addr, uint8_t fb, uint8_t inst, uint16_t fkt, uint32_t op, const uint8_t* d, unsigned n)
{
    const struct source_msg* m = &sent[i].m;
    return i < nsent && m->addr == addr && m->fblock == fb && m->inst == inst && m->fkt == fkt && m->op == op && m->len == n
        && !memcmp(m->data, d, n);
}

/* a new session at t, CarPlay on the screen: the music asks 0x315 (the table before: tb), granted, the table after: ta */
static void session_grant(long long t, const uint8_t* tb, uint16_t nb, const uint8_t* ta, uint16_t na);

static int table_read(int i) { return i < nsent && sent[i].m.fkt == 0xc03 && sent[i].m.op == 0x1 && sent[i].m.fblock == 0x03; }
static void handle_of(int i, uint8_t h[2]) { h[0] = sent[i].d[0]; h[1] = sent[i].d[1]; }

static void session_grant(long long t, const uint8_t* tb, uint16_t nb, const uint8_t* ta, uint16_t na)
{
    uint8_t h[2];
    nsent = 0;
    source_init(fake_send);
    source_screen(t);
    source_want(0, 1);
    source_tick(t);
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, tb, nb, t + 10);
    source_tick(t + 20);
    handle_of(nsent - 1, h);
    in(0x0101, 0x03, 0x00, 0x053, 0xd, h, 2, t + 100);
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, ta, na, t + 150);
    source_tick(t + 200);
}

static int asks(int i, uint16_t c)
{
    return i >= 0 && i < nsent && sent[i].m.fkt == 0x053 && sent[i].m.op == 0x6 && ((sent[i].d[2] << 8) | sent[i].d[3]) == c;
}

/* iDrive brings back its last source by itself early in a session (Jiraiya43's issue #393, PR #411) */
static void idrive_own_source(void)
{
    static const uint8_t none[] = {0, 0, 0x00, 0x84, 2, 0x00, 0x85, 2},
                         w315[] = {0, 0, 0x00, 0x84, 2, 0x00, 0x85, 2, 0x03, 0x15, 3},
                         bt[] = {0, 0, 0x00, 0x84, 2, 0x00, 0x85, 2, 0x00, 0xa0, 2},
                         two[] = {0, 0, 0x00, 0x84, 2, 0x00, 0x85, 2, 0x00, 0xa0, 2, 0x01, 0x00, 2};
    uint8_t h[2];
    long long t;
    int b;

    /* 3 s into the session, nothing touched: Bluetooth audio (0x0A0) in 0x315's place */
    t = 100000;
    session_grant(t, none, sizeof(none), w315, sizeof(w315));
    check(source_held(0), "iDrive's own: 0x315 held");
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, bt, sizeof(bt), t + 3000);
    check(!source_held(0) && !source_taken(0) && !source_refused(0), "iDrive's own: not taken, the iPhone not told");
    b = nsent;
    source_tick(t + 4000);
    source_tick(t + 4999);
    check(nsent == b, "iDrive's own: nothing asked for 2 s");
    source_tick(t + 5000);
    check(nsent == b + 1 && table_read(b), "iDrive's own: after 2 s the table read first");
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, bt, sizeof(bt), t + 5010);
    source_tick(t + 5020);
    check(asks(nsent - 1, 0x315), "iDrive's own: then 0x315 asked again");
    handle_of(nsent - 1, h);
    in(0x0101, 0x03, 0x00, 0x053, 0xd, h, 2, t + 5100);
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, w315, sizeof(w315), t + 5150);
    check(source_held(0), "iDrive's own: 0x315 held again");
    source_want(0, 0);
    source_tick(t + 6000);
    check(asks(nsent - 1, 0x0a0), "iDrive's own: at the end the source iDrive brought back (0x0A0) built again");

    /* once a session: the second time the driver's choice */
    t = 200000;
    session_grant(t, none, sizeof(none), w315, sizeof(w315));
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, bt, sizeof(bt), t + 3000);
    source_tick(t + 5000);
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, bt, sizeof(bt), t + 5010);
    source_tick(t + 5020);
    handle_of(nsent - 1, h);
    in(0x0101, 0x03, 0x00, 0x053, 0xd, h, 2, t + 5100);
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, w315, sizeof(w315), t + 5150);
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, bt, sizeof(bt), t + 9000);
    b = nsent;
    source_tick(t + 12000);
    check(source_taken(0) && nsent == b, "once a session: the second time taken, not asked again");
    source_want(0, 0);

    /* the driver's hand in the 2 s before asking again: his choice */
    t = 300000;
    session_grant(t, none, sizeof(none), w315, sizeof(w315));
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, bt, sizeof(bt), t + 3000);
    source_input(t + 3500, 0);
    source_tick(t + 3600);
    b = nsent;
    source_tick(t + 5100);
    check(source_taken(0) && nsent == b, "a hand within the 2 s: taken, not asked again");
    source_want(0, 0);

    /* after 30 s: the driver's choice */
    t = 400000;
    session_grant(t, none, sizeof(none), w315, sizeof(w315));
    source_tick(t + 30000);
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, bt, sizeof(bt), t + 30001);
    b = nsent;
    source_tick(t + 33000);
    check(source_taken(0) && nsent == b, "after 30 s: taken");
    source_want(0, 0);

    /* two new connections in 0x315's place: not one source brought back, the driver's choice */
    t = 500000;
    session_grant(t, none, sizeof(none), w315, sizeof(w315));
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, two, sizeof(two), t + 3000);
    b = nsent;
    source_tick(t + 6000);
    check(source_taken(0) && nsent == b, "two new connections: taken");
    source_want(0, 0);

    /* a phone call on CarPlay: not iDrive's own */
    t = 600000;
    session_grant(t, none, sizeof(none), w315, sizeof(w315));
    source_call(1);
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, bt, sizeof(bt), t + 3000);
    source_call(0);
    b = nsent;
    source_tick(t + 6000);
    check(source_taken(0) && nsent == b, "a call on: taken");
    source_want(0, 0);

    /* the controller on iDrive since CarPlay took the screen, 9 s before: the driver's choice */
    t = 700000;
    session_grant(t, none, sizeof(none), w315, sizeof(w315));
    source_input(t + 1000, 1);
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, bt, sizeof(bt), t + 10000);
    b = nsent;
    source_tick(t + 13000);
    check(source_taken(0) && nsent == b, "iDrive used since CarPlay took the screen: taken");
    source_want(0, 0);

    /* iDrive used before the session (CarPlay took the screen after), CarPlay's controller 7 s before: iDrive's own */
    t = 800000;
    source_input(t - 1000, 1);
    session_grant(t, none, sizeof(none), w315, sizeof(w315));
    source_input(t + 1000, 0);
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, bt, sizeof(bt), t + 8000);
    check(!source_taken(0), "iDrive used before the session, CarPlay's controller 7 s before: iDrive's own");
    source_tick(t + 10000);
    check(table_read(nsent - 1), "and asked again after 2 s");
    source_want(0, 0);
}

int main(void)
{
    static const uint8_t nr2[] = {2}, sasm[] = {0x24, 0x70, 2, 4},
                         sasm_res[] = {0x24, 0x70, 2, 4, 0x00, 0x01, 0x02, 0x03}, alloc_res[] = {2, 0, 0x00, 0x01, 0x02, 0x03},
                         act[] = {2, 1}, dealloc[] = {0x24, 0x70, 2, 0x00, 0x01, 0x02, 0x03},
                         radio[] = {0, 0, 0x00, 0x01, 1, 0x00, 0x58, 1}, with315[] = {0, 0, 0x03, 0x15, 1, 0x00, 0x58, 1},
                         t001[] = {0, 0, 0x00, 0x01, 1, 0x00, 0x58, 1}, err_fkt[] = {0x03};
    uint8_t h[2];
    int b;
    setvbuf(stdout, 0, _IOLBF, 0);
    source_init(fake_send);

    /* the music starts: the table read first, then 0x315 asked once */
    source_want(0, 1);
    source_tick(0);
    check(nsent == 1 && table_read(0), "music: the table read before asking");
    source_tick(10);
    check(nsent == 1, "nothing else until the table comes");
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, radio, 8, 50);
    source_tick(60);
    b = nsent - 1;
    check(nsent == 2 && sent[b].m.fkt == 0x053 && sent[b].m.op == 0x6 && sent[b].d[2] == 0x03 && sent[b].d[3] == 0x15,
          "then BuildHighSyncConnection 0x315");
    handle_of(b, h);
    source_tick(70);
    check(nsent == 2, "asked once");
    in(0x0101, 0x03, 0x00, 0x053, 0xa, h, 2, 100);
    /* the ConnectionMaster asks the source: Allocate 2 */
    in(0x0101, 0x24, 0x70, 0x101, 0x2, nr2, 1, 200);
    check(nsent == 3 && is(2, 0xffff, 0xf3, 0x08, 0x200, 0x2, sasm, 4), "Allocate 2: the audio stream manager asked [24 70 02 04]");
    in(0x0102, 0xf3, 0x08, 0x200, 0xc, sasm_res, 8, 300);
    check(nsent == 4 && is(3, 0x0101, 0x24, 0x70, 0x101, 0xc, alloc_res, 6), "the channels given to the asker: [02 00 channels]");
    in(0x0101, 0x24, 0x70, 0x103, 0x2, act, 2, 400);
    check(nsent == 5 && is(4, 0x0101, 0x24, 0x70, 0x103, 0xc, act, 2), "SourceActivity repeated as its Result");
    check(!source_held(0), "not held before the car's answer");
    in(0x0101, 0x03, 0x00, 0x053, 0xd, h, 2, 500);
    check(source_held(0) && source_busy() && nsent == 6 && table_read(5), "0x315 granted: held, the table read again");
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, with315, 8, 550);   /* 0x001 (the radio) left */
    source_tick(600);
    check(nsent == 6, "nothing more asked while held");
    /* a second Allocate of the same source: answered at once with its channels */
    in(0x0101, 0x24, 0x70, 0x101, 0x2, nr2, 1, 700);
    check(nsent == 7 && is(6, 0x0101, 0x24, 0x70, 0x101, 0xc, alloc_res, 6), "allocated already: the same channels at once");
    in(0x0101, 0x24, 0x70, 0x101, 0x1, nr2, 1, 710);
    check(nsent == 8 && sent[7].m.op == 0xf && sent[7].d[0] == 0x04, "Allocate as a Get: error 04 (op type)");
    in(0x0105, 0x24, 0x70, 0x434, 0x1, 0, 0, 720);
    check(nsent == 9 && is(8, 0x0105, 0x24, 0x70, 0x434, 0xf, err_fkt, 1), "unknown function: error 03");
    /* CarPlay's music ends (the session): the radio built again, the table checked */
    source_want(0, 0);
    source_tick(800);
    b = nsent - 1;
    check(nsent == 10 && sent[b].m.fkt == 0x053 && sent[b].d[2] == 0x00 && sent[b].d[3] == 0x01 && !source_held(0),
          "music given back: 0x001 (what 0x315 replaced) built again");
    handle_of(b, h);
    in(0x0101, 0x24, 0x70, 0x102, 0x2, nr2, 1, 850);   /* the car takes our source away */
    check(nsent == 12 && is(10, 0xffff, 0xf3, 0x08, 0x201, 0x2, dealloc, 7) && table_read(11),
          "DeAllocate: the channels given back to the manager, the table read");
    in(0x0102, 0xf3, 0x08, 0x201, 0xc, sasm, 3, 870);
    check(nsent == 13 && is(12, 0x0101, 0x24, 0x70, 0x102, 0xc, nr2, 1), "DeAllocate's Result [02]");
    in(0x0101, 0x03, 0x00, 0x053, 0xd, h, 2, 900);
    check(nsent == 14 && table_read(13) && source_busy(), "rebuild done: the table read to check");
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, t001, 8, 950);
    check(!source_busy() && nsent == 14, "0x315 gone: given back, nothing more");

    /* a new play; the driver picks the radio meanwhile: not asked again while that music goes on */
    source_want(0, 1);
    source_tick(1000);
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, radio, 8, 1010);
    source_tick(1020);
    handle_of(nsent - 1, h);
    in(0x0101, 0x03, 0x00, 0x053, 0xd, h, 2, 1100);
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, with315, 8, 1150);
    check(source_held(0), "held again");
    b = nsent;
    source_input(1190, 1);   /* the driver's controller on iDrive: his radio (not iDrive's own doing) */
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, t001, 8, 1200);
    source_tick(1300);
    source_tick(1400);
    check(!source_held(0) && nsent == b && !source_busy() && source_taken(0),
          "0x315 left the table (the driver's radio): taken, not asked again");
    source_want(0, 0);
    source_tick(1500);
    check(nsent == b, "and nothing given back (it is not ours any more)");

    /* refused: not asked again until a new play */
    source_want(0, 1);
    source_tick(1999);
    check(!source_taken(0), "a new play: no longer taken");
    source_tick(2000);
    source_tick(2000 + 2100);   /* no table in 2 s: asked all the same */
    b = nsent - 1;
    check(sent[b].m.fkt == 0x053, "no table in 2 s: 0x315 asked all the same");
    handle_of(b, h);
    {
        uint8_t e[3] = {h[0], h[1], 0x41};
        in(0x0101, 0x03, 0x00, 0x053, 0x9, e, 3, 4200);
    }
    b = nsent;
    source_tick(4300);
    source_tick(4400);
    check(nsent == b && !source_held(0) && !source_busy(), "refused: not asked again");
    check(source_refused(0), "refused: the sound told at once");
    source_want(0, 0);

    /* the stream manager does not answer: the asker gets an error after 3 s */
    {
        static const uint8_t nr5[] = {5};
        in(0x0101, 0x24, 0x70, 0x101, 0x2, nr5, 1, 5000);
        b = nsent;
        source_tick(8100);
        check(nsent == b + 1 && sent[b].m.fkt == 0x101 && sent[b].m.op == 0xf && sent[b].d[0] == 0x40, "no channels in 3 s: error 40");
    }
    /* another source's answer of the manager is not ours; a source number out of range */
    {
        static const uint8_t usb[] = {0x24, 0x82, 2, 4, 9, 9, 9, 9}, bad[] = {12};
        b = nsent;
        in(0x0102, 0xf3, 0x08, 0x200, 0xc, usb, 8, 9000);
        check(nsent == b, "the USB player's channels left alone");
        in(0x0101, 0x24, 0x70, 0x101, 0x2, bad, 1, 9100);
        check(nsent == b + 1 && sent[b].m.op == 0xf && sent[b].d[0] == 0x06, "source 12: error 06 (parameter)");
    }
    /* the prompts: 0x31A asked at once and removed after */
    source_want(1, 1);
    source_tick(10000);
    b = nsent - 1;
    check(sent[b].m.fkt == 0x053 && sent[b].d[2] == 0x03 && sent[b].d[3] == 0x1a, "prompt: 0x31A asked (no table first)");
    handle_of(b, h);
    in(0x0101, 0x03, 0x00, 0x053, 0xd, h, 2, 10100);
    check(source_held(1), "0x31A held");
    source_want(1, 0);
    source_tick(10200);
    b = nsent - 1;
    check(!source_held(1) && sent[b].m.fkt == 0x054 && sent[b].d[3] == 0x1a, "prompt over: RemoveHighSyncConnection 0x31A");
    handle_of(b, h);
    in(0x0101, 0x03, 0x00, 0x054, 0xd, h, 2, 10300);
    in(0x0101, 0x03, 0x00, 0xc03, 0xc, t001, 8, 10350);
    check(!source_busy(), "0x31A given back");
    /* Siri: 0x319, not answered: removed all the same after 15 s, the late grant ignored */
    source_want(2, 1);
    source_tick(11000);
    b = nsent - 1;
    check(sent[b].m.fkt == 0x053 && sent[b].d[3] == 0x19, "Siri: 0x319 asked");
    handle_of(b, h);
    source_tick(11000 + 15000);
    check(nsent == b + 1 && !source_refused(2), "no answer yet in 15 s: waiting");
    source_tick(11000 + 15001);
    b = nsent - 1;
    check(sent[b].m.fkt == 0x054 && sent[b].d[3] == 0x19 && source_refused(2) && !source_held(2) && source_busy(),
          "no answer in 15 s: RemoveHighSyncConnection 0x319 all the same, the sound told");
    in(0x0101, 0x03, 0x00, 0x053, 0xd, h, 2, 26100);   /* the build granted late */
    check(!source_held(2), "the late grant of the build ignored");
    {
        uint8_t hr[2];
        handle_of(b, hr);
        in(0x0101, 0x03, 0x00, 0x054, 0xd, hr, 2, 26200);
        check(table_read(nsent - 1), "removal done: the table checked");
        in(0x0101, 0x03, 0x00, 0xc03, 0xc, t001, 8, 26250);
        check(!source_busy(), "0x319 given back");
    }
    source_tick(26300);
    check(sent[nsent - 1].m.op == 0xc || sent[nsent - 1].m.fkt != 0x053, "not asked again while still wanted");
    /* vmostd does not take a request: sent again at the next tick */
    source_want(2, 0);
    source_tick(11000 + 16000);
    refuse_send = 1;
    source_want(1, 1);
    source_tick(30000);
    refuse_send = 0;
    b = nsent;
    source_tick(30100);
    check(nsent == b + 1 && sent[b].m.fkt == 0x053 && sent[b].d[3] == 0x1a, "a build vmostd did not take is sent again");

    /* the same answer for a route granted before in this run: the ignition off, not a missing connection (Jiraiya43's
     * change #447): asked again at the next prompt */
    handle_of(b, h);
    {
        uint8_t e[6] = {h[0], h[1], 0x07, 0x01, 0x03, 0x1a};
        in(0x0101, 0x03, 0x00, 0x053, 0x9, e, 6, 30150);
    }
    check(source_refused(1) && !source_held(1) && !source_busy(), "0x31A granted before, now ErrorCode 07: refused");
    source_want(1, 0);
    source_tick(30200);
    source_want(1, 1);
    b = nsent;
    source_tick(30300);
    check(nsent == b + 1 && sent[b].m.fkt == 0x053 && sent[b].d[3] == 0x1a, "granted before: asked again at the next prompt");

    /* oguzkarcan's car (EntryNav2 without CarPlay): 0x31A refused with ErrorCode 07, ErrorInfo 01 03 1a: the connection
     * is not in this car; never asked again, the sound told at once each time */
    source_init(fake_send);   /* a run in which it was never granted */
    source_want(1, 1);
    b = nsent;
    source_tick(30100);
    check(nsent == b + 1 && sent[b].d[3] == 0x1a, "a new run: 0x31A asked");
    handle_of(b, h);
    {
        uint8_t e[6] = {h[0], h[1], 0x07, 0x01, 0x03, 0x1a};
        in(0x0101, 0x03, 0x00, 0x053, 0x9, e, 6, 30150);
    }
    check(source_refused(1) && !source_held(1) && !source_busy(), "0x31A not in this car: refused");
    source_want(1, 0);
    source_tick(30200);
    source_want(1, 1);   /* the next prompt */
    b = nsent;
    source_tick(30300);
    source_tick(30400);
    check(nsent == b && source_refused(1), "the next prompt: 0x31A not asked again, the sound told at once");
    source_want(1, 0);
    /* an Error (0xF) answer is final as an ErrorAck; another ErrorCode 07 parameter does not mean the connection */
    source_want(2, 1);
    source_tick(31000);
    b = nsent - 1;
    check(sent[b].m.fkt == 0x053 && sent[b].d[3] == 0x19, "Siri asked again (wanted anew)");
    handle_of(b, h);
    {
        uint8_t e[6] = {h[0], h[1], 0x07, 0x02, 0x00, 0x05};
        in(0x0101, 0x03, 0x00, 0x053, 0xf, e, 6, 31050);
    }
    check(source_refused(2) && !source_busy(), "Error 0xF: refused at once, not after 15 s");
    source_want(2, 0);
    source_tick(31100);
    source_want(2, 1);
    source_tick(31200);
    check(sent[nsent - 1].m.fkt == 0x053 && sent[nsent - 1].d[3] == 0x19 && !source_refused(2),
          "a parameter other than the connection: asked again at the next Siri");
    /* RequestConnection 0xce5 (StartResultAck [handle][requester u16][connection u16][class], zukica's car 2026-12-11):
     * ResultAck [handle][requester][1], as the factory CARPLAY; a Get of it, or a short one: error, nothing confirmed */
    {
        static const uint8_t rq[7] = {0xa6, 0x01, 0xec, 0x00, 0x03, 0x15, 0x00};
        static const uint8_t yes[5] = {0xa6, 0x01, 0xec, 0x00, 0x01};
        b = nsent;
        in(0x0100, 0x24, 0x70, 0xce5, 0x6, rq, 7, 32000);
        check(nsent == b + 1 && is(b, 0x0100, 0x24, 0x70, 0xce5, 0xd, yes, 5), "RequestConnection confirmed: ResultAck [a6 01 ec 00 01]");
        in(0x0100, 0x24, 0x70, 0xce5, 0x6, rq, 6, 32100);
        check(nsent == b + 2 && sent[b + 1].m.op == 0xf && sent[b + 1].d[0] == 0x03, "a short RequestConnection: error, not confirmed");
    }
    /* the car's notification requests (0x001): answered as before (error 03), not logged after the first 20, and the
     * 400 lines of the routes not used up by them */
    {
        int k, answered = 0;
        for (k = 0; k < 600; ++k) {
            nsent = 0;
            in(0x0100, 0x24, 0x70, 0x001, 0x1, 0, 0, 33000 + k);
            answered += nsent == 1 && sent[0].m.fkt == 0x001 && sent[0].m.op == 0xf && sent[0].d[0] == 0x03;
        }
        check(answered == 600, "600 notification requests: each answered error 03");
        nsent = 0;
        in(0x0100, 0x24, 0x70, 0x434, 0x1, 0, 0, 33700);
        check(nsent == 1 && sent[0].m.op == 0xf, "another request after them: still answered");
    }
    /* the steering wheel keys while CarPlay is the source (zukica's car, 2026-12-11): TrackInformation 0x434 Increment /
     * Decrement = next / previous, AuxIn_CarPlayControllerInput 0xcd3 PTT byte = Siri; not answered */
    {
        static const uint8_t step1[4] = {0, 0, 0, 1};
        static const uint8_t ptt_on[8] = {0, 0, 0, 0, 0, 0, 0, 1}, ptt_off[8] = {0};
        nsent = 0;
        nkeys = 0;
        in(0x0105, 0x24, 0x70, 0x434, 0x3, step1, 4, 35000);
        in(0x0105, 0x24, 0x70, 0x434, 0x4, step1, 4, 35100);
        check(nkeys == 4 && !strcmp(keys[0], "K 87 1") && !strcmp(keys[1], "K 87 0") && !strcmp(keys[2], "K 88 1")
              && !strcmp(keys[3], "K 88 0") && nsent == 0, "right / left arrow: next / previous track pressed and let go, not answered");
        nkeys = 0;
        in(0x0105, 0x24, 0x70, 0xcd3, 0x0, ptt_on, 8, 35200);
        in(0x0105, 0x24, 0x70, 0xcd3, 0x0, ptt_on, 8, 35250);
        in(0x0105, 0x24, 0x70, 0xcd3, 0x0, ptt_off, 8, 35300);
        check(nkeys == 2 && !strcmp(keys[0], "K 84 1") && !strcmp(keys[1], "K 84 0") && nsent == 0,
              "voice button: Siri down once, up once, not answered");
    }
    idrive_own_source();
    if (!fails)
        printf("SOURCE TEST OK\n");
    return fails ? 1 : 0;
}
