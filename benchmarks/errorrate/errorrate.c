/* errorrate.c -- combined-log error-rate analytics in C.
 * fgets + POSIX regex extraction + own hash table + SHA-256.
 * Same output as the other versions. */
#include <regex.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t h[8]; uint64_t len; unsigned char buf[64]; size_t buflen; } Sha256;
static const uint32_t K256[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
static uint32_t rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
static void sha256_block(Sha256* s, const unsigned char* p) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[i*4] << 24 | (uint32_t)p[i*4+1] << 16 | (uint32_t)p[i*4+2] << 8 | p[i*4+3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i-15],7) ^ rotr32(w[i-15],18) ^ (w[i-15] >> 3);
        uint32_t s1 = rotr32(w[i-2],17) ^ rotr32(w[i-2],19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    uint32_t a=s->h[0],b=s->h[1],c=s->h[2],d=s->h[3],e=s->h[4],f=s->h[5],g=s->h[6],h=s->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = rotr32(e,6) ^ rotr32(e,11) ^ rotr32(e,25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + S1 + ch + K256[i] + w[i];
        uint32_t S0 = rotr32(a,2) ^ rotr32(a,13) ^ rotr32(a,22);
        uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + mj;
        h=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
    }
    s->h[0]+=a; s->h[1]+=b; s->h[2]+=c; s->h[3]+=d; s->h[4]+=e; s->h[5]+=f; s->h[6]+=g; s->h[7]+=h;
}
static void sha256_hex(const char* input, char out[65]) {
    Sha256 s;
    s.h[0]=0x6a09e667; s.h[1]=0xbb67ae85; s.h[2]=0x3c6ef372; s.h[3]=0xa54ff53a;
    s.h[4]=0x510e527f; s.h[5]=0x9b05688c; s.h[6]=0x1f83d9ab; s.h[7]=0x5be0cd19;
    size_t len = strlen(input);
    uint64_t bitlen = (uint64_t)len * 8;
    size_t full = len / 64 * 64;
    for (size_t off = 0; off < full; off += 64) sha256_block(&s, (const unsigned char *)input + off);
    unsigned char tail[128];
    size_t rem = len - full;
    memcpy(tail, input + full, rem);
    tail[rem++] = 0x80;
    if (rem > 56) { while (rem < 64) tail[rem++] = 0; sha256_block(&s, tail); rem = 0; }
    while (rem < 56) tail[rem++] = 0;
    for (int i = 7; i >= 0; i--) tail[rem++] = (unsigned char)(bitlen >> (i * 8));
    sha256_block(&s, tail);
    const char* hexd = "0123456789abcdef";
    for (int i = 0; i < 8; i++)
        for (int j = 28; j >= 0; j -= 4) *out++ = hexd[(s.h[i] >> j) & 0xf];
    *out = 0;
}


typedef struct { char *key; long long total, errors, bytes; int used; } Entry;

static uint64_t hash_str(const char *s) {
    uint64_t h = 1469598103934665603ULL;
    while (*s) { h ^= (unsigned char)*s++; h *= 1099511628211ULL; }
    return h;
}

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "/tmp/opencode/combined.log";
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "cannot open %s\n", path); return 1; }
    regex_t re;
    if (regcomp(&re, "^[^ ]+ - - \\[[^]]*\\] \"[^\"]* ([^ ?][^ ?]*)(\\?[^ ]*)? [^\"]*\" ([0-9]+) ([0-9]+) ", REG_EXTENDED) != 0) return 1;
    size_t cap = 256, nent = 0;
    Entry *tab = calloc(cap, sizeof(Entry));
    char line[2048];
    while (fgets(line, sizeof line, f)) {
        regmatch_t m[5];
        if (regexec(&re, line, 5, m, 0) != 0) continue;
        if (m[3].rm_so < 0) continue;
        char ep[256];
        size_t el = (size_t)(m[1].rm_eo - m[1].rm_so);
        if (el >= sizeof ep) continue;
        memcpy(ep, line + m[1].rm_so, el);
        ep[el] = 0;
        long long st = strtoll(line + m[3].rm_so, NULL, 10);
        long long byt = strtoll(line + m[4].rm_so, NULL, 10);
        if ((nent + 1) * 10 > cap * 7) {
            size_t ncap = cap * 2;
            Entry *nt = calloc(ncap, sizeof(Entry));
            for (size_t i = 0; i < cap; i++) {
                if (!tab[i].used) continue;
                size_t j = (size_t)hash_str(tab[i].key) & (ncap - 1);
                while (nt[j].used) j = (j + 1) & (ncap - 1);
                nt[j] = tab[i];
            }
            free(tab);
            tab = nt;
            cap = ncap;
        }
        size_t mask = cap - 1;
        size_t i = (size_t)hash_str(ep) & mask;
        while (tab[i].used && strcmp(tab[i].key, ep) != 0) i = (i + 1) & mask;
        Entry *e = &tab[i];
        if (!e->used) {
            e->used = 1;
            e->key = strdup(ep);
            e->total = e->errors = e->bytes = 0;
            nent++;
        }
        e->total++;
        e->bytes += byt;
        if (st >= 400) e->errors++;
    }
    fclose(f);
    regfree(&re);
    Entry **rows = malloc((nent ? nent : 1) * sizeof(Entry *));
    size_t nr = 0;
    for (size_t i = 0; i < cap; i++) if (tab[i].used) rows[nr++] = &tab[i];
    char *rep = NULL;
    size_t repsz = 0;
    FILE *ms = open_memstream(&rep, &repsz);
    int printed = 0;
    while (printed < 10 && printed < (int)nr) {
        int best = -1;
        for (size_t i = 0; i < nr; i++) {
            if (rows[i]->used != 1) continue;
            if (best < 0 || rows[i]->errors > rows[best]->errors ||
                (rows[i]->errors == rows[best]->errors && strcmp(rows[i]->key, rows[best]->key) < 0))
                best = (int)i;
        }
        Entry *e = rows[best];
        e->used = 2;
        fprintf(ms, "endpoint=%s total=%lld errors=%lld bytes=%lld\n", e->key, e->total, e->errors, e->bytes);
        printed++;
    }
    fclose(ms);
    char hex[65];
    sha256_hex(rep, hex);
    fwrite(rep, 1, repsz, stdout);
    printf("sha256=%s\n", hex);
    return 0;
}
