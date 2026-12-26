/* Pairing, host test: SRP proofs when A or B starts with a zero byte (the iPhone's side computed here as Apple does:
 * u from the padded values, the proofs from the values without leading zeros), and a pair-verify M3 whose T_DATA is
 * longer than the buffer it is decrypted into (under AddressSanitizer). SPDX-License-Identifier: GPL-3.0-only */
#include "../../src/cp_airplay.c"
#include "mbedtls/bignum.h"
#include "mbedtls/sha512.h"

struct cp_options g_opt;
#define LEN 384
static const char N_HEXT[] =
#include "n_hex.inc"
    ;
static int g_failed;
static void check(const char* what, int ok)
{
    printf("%s: %s\n", ok ? "ok" : "FAIL", what);
    g_failed += !ok;
}

struct h { unsigned char b[2048]; unsigned n; };
static void add(struct h* h, const void* p, unsigned n)
{
    memcpy(h->b + h->n, p, n);
    h->n += n;
}
static void done(struct h* h, unsigned char out[64])
{
    mbedtls_sha512(h->b, h->n, out, 0);
    h->n = 0;
}
static const unsigned char* strip(const unsigned char* p, unsigned* n)
{
    for (*n = LEN; *n > 1 && !*p; --*n)
        ++p;
    return p;
}

/* one M3: the client's private key `a`; want_zero_a: go on from `seed` until A starts with a zero byte */
static int exchange(struct srp* s, int want_zero_a)
{
    mbedtls_mpi N, g, a, A, B, x, u, k, S, t, e;
    unsigned char ab[32], pa[LEN], gb[LEN], nb[LEN], sb[LEN], hh[64], hn[64], hg[64], hu[64], xh[64], K[64], sK[64];
    unsigned char M1[64], M2[64], want2[64], five = 5;
    static struct h h;
    const unsigned char *ua, *ub;
    unsigned uan, ubn, i, seed = 1;
    int ok;
    mbedtls_mpi_init(&N); mbedtls_mpi_init(&g); mbedtls_mpi_init(&a); mbedtls_mpi_init(&A); mbedtls_mpi_init(&B);
    mbedtls_mpi_init(&x); mbedtls_mpi_init(&u); mbedtls_mpi_init(&k); mbedtls_mpi_init(&S); mbedtls_mpi_init(&t);
    mbedtls_mpi_init(&e);
    mbedtls_mpi_read_string(&N, 16, N_HEXT);
    mbedtls_mpi_lset(&g, 5);
    memset(ab, 0x21, sizeof(ab));
    do {
        ++seed;
        memcpy(ab, &seed, sizeof(seed));
        mbedtls_mpi_read_binary(&a, ab, sizeof(ab));
        mbedtls_mpi_exp_mod(&A, &g, &a, &N, 0);
        mbedtls_mpi_write_binary(&A, pa, LEN);
    } while (want_zero_a && pa[0]);
    mbedtls_mpi_write_binary(&N, nb, LEN);
    mbedtls_mpi_write_binary(&g, gb, LEN);
    add(&h, "Pair-Setup:3939", 15); done(&h, hh);
    add(&h, s->salt, 16); add(&h, hh, 64); done(&h, xh);
    mbedtls_mpi_read_binary(&x, xh, 64);
    add(&h, nb, LEN); add(&h, gb, LEN); done(&h, hh);
    mbedtls_mpi_read_binary(&k, hh, 64);
    add(&h, pa, LEN); add(&h, s->B, LEN); done(&h, hh);
    mbedtls_mpi_read_binary(&u, hh, 64);
    /* S = (B - k g^x)^(a + u x) */
    mbedtls_mpi_read_binary(&B, s->B, LEN);
    mbedtls_mpi_exp_mod(&t, &g, &x, &N, 0);
    mbedtls_mpi_mul_mpi(&t, &t, &k);
    mbedtls_mpi_sub_mpi(&t, &B, &t);
    mbedtls_mpi_mod_mpi(&t, &t, &N);
    mbedtls_mpi_mul_mpi(&e, &u, &x);
    mbedtls_mpi_add_mpi(&e, &e, &a);
    mbedtls_mpi_exp_mod(&S, &t, &e, &N, 0);
    mbedtls_mpi_write_binary(&S, sb, mbedtls_mpi_size(&S));
    add(&h, sb, mbedtls_mpi_size(&S)); done(&h, K);
    add(&h, nb, LEN); done(&h, hn);
    add(&h, &five, 1); done(&h, hg);
    for (i = 0; i < 64; ++i)
        hn[i] ^= hg[i];
    add(&h, "Pair-Setup", 10); done(&h, hu);
    ua = strip(pa, &uan);
    ub = strip(s->B, &ubn);
    add(&h, hn, 64); add(&h, hu, 64); add(&h, s->salt, 16); add(&h, ua, uan); add(&h, ub, ubn); add(&h, K, 64);
    done(&h, M1);
    ok = !srp_verify(s, ua, uan, M1, 64, sK, M2);
    add(&h, ua, uan); add(&h, M1, 64); add(&h, K, 64); done(&h, want2);
    return ok && !memcmp(sK, K, 64) && !memcmp(M2, want2, 64);
}

int main(void)
{
    static struct srp s;
    static struct session ss;
    static struct request q;
    static struct response r;
    static unsigned char body[512], data[260];
    unsigned at = 0;
    int i;

    setvbuf(stdout, 0, _IONBF, 0);
    check("random generator seeded", !cp_random_init());
    check("pairing SRP starts", !srp_start(&s, "Pair-Setup", "3939"));
    check("proofs right for an ordinary A", exchange(&s, 0));
    check("proofs right when A starts with a zero byte", exchange(&s, 1));
    for (i = 0; i < 5000; ++i) {
        if (srp_start(&s, "Pair-Setup", "3939") || !s.B[0])
            break;
    }
    check("a B starting with a zero byte found", !s.B[0]);
    check("proofs right when B starts with a zero byte", exchange(&s, 0));

    memset(data, 0x33, sizeof(data));
    tlv_byte(body, &at, T_STATE, 3);
    tlv_put(body, &at, T_DATA, data, sizeof(data));   /* 260 bytes: 244 to decrypt into 200 */
    q.body = body;
    q.body_n = at;
    pair_verify(&ss, &q, &r);
    check("a too long pair-verify M3 is refused without writing past the buffer", r.body_n >= 3);
    printf("%s\n", g_failed ? "FAILED" : "all passed");
    return g_failed != 0;
}
