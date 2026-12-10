/* a fake libasound.so.2 for the host test: playback paced at its rate and counted; capture gives a -20 dBFS tone;
 * "busy" refuses with EBUSY, as dshare when the car's player holds the channels */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
struct pcm { int capture; unsigned rate, ch; unsigned long phase; };
unsigned long long fake_played, fake_opens, fake_closes;
int snd_pcm_open(void** p, const char* name, int stream, int mode)
{
    struct pcm* q;
    (void)mode;
    if (!strcmp(name, "busy"))
        return -EBUSY;
    q = calloc(1, sizeof(*q));
    q->capture = stream == 1;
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
    return 0;
}
long snd_pcm_writei(void* p, const void* b, unsigned long n)
{
    struct pcm* q = p;
    (void)b;
    usleep((useconds_t)(n * 1000000ULL / q->rate));
    fake_played += n;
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
