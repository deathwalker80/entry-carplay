/* a fake libasound.so.2 for the host test: playback paced at its rate and counted; capture gives a -20 dBFS tone;
 * "busy" refuses with EBUSY, "busy_twice" the first two times */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
struct pcm { int capture; unsigned rate, ch; unsigned long phase; int slot; short last; };
unsigned long long fake_played, fake_opens, fake_closes;
/* per output name: frames, the loudest sample, sign changes of the first channel, the rate and channels set */
struct fake_out { char name[32]; unsigned long long frames, crossings, loud; int peak; unsigned rate, ch, opens; };
struct fake_out fake_outs[8];
int fake_nouts;
static int slot_of(const char* name)
{
    int i;
    for (i = 0; i < fake_nouts; ++i)
        if (!strcmp(fake_outs[i].name, name))
            return i;
    if (fake_nouts == 8)
        return 7;
    strncpy(fake_outs[fake_nouts].name, name, 31);
    return fake_nouts++;
}
int snd_pcm_open(void** p, const char* name, int stream, int mode)
{
    struct pcm* q;
    (void)mode;
    if (!strcmp(name, "busy"))
        return -EBUSY;
    if (!strcmp(name, "busy_twice")) {
        static int left = 2;
        if (left && left--)
            return -EBUSY;
    }
    q = calloc(1, sizeof(*q));
    q->capture = stream == 1;
    q->slot = q->capture ? -1 : slot_of(name);
    if (q->slot >= 0)
        ++fake_outs[q->slot].opens;
    *p = q;
    ++fake_opens;
    return 0;
}
int snd_pcm_set_params(void* p, int fmt, int acc, unsigned ch, unsigned rate, int soft, unsigned lat)
{
    struct pcm* q = p;
    (void)fmt; (void)acc; (void)soft; (void)lat;
    q->rate = rate;
    q->ch = ch;
    if (q->slot >= 0) {
        fake_outs[q->slot].rate = rate;
        fake_outs[q->slot].ch = ch;
    }
    return 0;
}
long snd_pcm_writei(void* p, const void* b, unsigned long n)
{
    struct pcm* q = p;
    const short* s = b;
    unsigned long i;
    usleep((useconds_t)(n * 1000000ULL / q->rate));
    fake_played += n;
    if (q->slot >= 0) {
        struct fake_out* o = &fake_outs[q->slot];
        for (i = 0; i < n; ++i) {
            const short v = s[i * q->ch];
            if (v > o->peak)
                o->peak = v;
            if (v > 100 || v < -100) {   /* sound, not the silence of an output kept open */
                ++o->loud;
                if ((v >= 0) != (q->last >= 0))
                    ++o->crossings;
                q->last = v;
            }
        }
        o->frames += n;
    }
    return (long)n;
}
long snd_pcm_readi(void* p, void* b, unsigned long n)
{
    struct pcm* q = p;
    short* s = b;
    unsigned long i, k;
    usleep((useconds_t)(n * 1000000ULL / q->rate));
    for (i = 0; i < n; ++i, ++q->phase)   /* a square wave of +-3277: -20 dBFS */
        for (k = 0; k < q->ch; ++k)
            s[i * q->ch + k] = (short)((q->phase / 20) % 2 ? 3277 : -3277);
    return (long)n;
}
int snd_pcm_wait(void* p, int ms) { (void)p; (void)ms; return 1; }
int snd_pcm_recover(void* p, int e, int silent) { (void)p; (void)silent; return e; }
int snd_pcm_close(void* p) { free(p); ++fake_closes; return 0; }
const char* snd_strerror(int e) { return e == -EBUSY ? "Device or resource busy" : "error"; }
