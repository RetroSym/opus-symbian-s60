/* Voice messages as Telegram and others send them (Ogg Opus, RFC 7845) <-> 16-bit PCM WAV. See voicefile.h.
 * The Ogg file comes from the network: every length is checked before use. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <opus.h>
#include "voicefile.h"

#define OUT_RATE 16000
#define MAX_PCM 1920            /* 120 ms at 16 kHz, the longest Opus packet */
#define MAX_PACKET 61440
#define PAGE_PACKETS 50         /* 1 s of 20 ms packets */
#define ENC_PACKET 400          /* below 2 lacing bytes, so 50 packets always fit a page */

static void put16(unsigned char *p, unsigned v) { p[0] = v & 255; p[1] = (v >> 8) & 255; }
static void put32(unsigned char *p, unsigned long v)
{
    put16(p, (unsigned)(v & 0xffff));
    put16(p + 2, (unsigned)((v >> 16) & 0xffff));
}
static unsigned get16(const unsigned char *p) { return p[0] | (p[1] << 8); }
static unsigned long get32(const unsigned char *p)
{
    return get16(p) | ((unsigned long)get16(p + 2) << 16);
}

static long file_size(FILE *f)
{
    long n;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    return n;
}

static int wav_header(FILE *f, unsigned long bytes)
{
    unsigned char h[44];
    memcpy(h, "RIFF", 4); put32(h + 4, 36 + bytes);
    memcpy(h + 8, "WAVEfmt ", 8); put32(h + 16, 16);
    put16(h + 20, 1); put16(h + 22, 1);
    put32(h + 24, OUT_RATE); put32(h + 28, OUT_RATE * 2);
    put16(h + 32, 2); put16(h + 34, 16);
    memcpy(h + 36, "data", 4); put32(h + 40, bytes);
    return fwrite(h, 1, 44, f) == 44;
}

/* ---------------------------------------------------------------- decode */

typedef struct {
    OpusDecoder *dec;
    FILE *out;
    opus_int16 *pcm;
    int packets;             /* seen so far: 0 = OpusHead, 1 = OpusTags */
    long preskip, skip;      /* samples to drop at the start: all, still to do */
    unsigned long samples;
    unsigned long end;       /* where the last page says to stop, 0 = not known */
    vf_job *job;
} decoder;

static int dec_packet(decoder *d, const unsigned char *p, long n)
{
    int got, off = 0, i, err;
    unsigned char *b;
    if (d->packets == 0) {
        if (n < 19 || memcmp(p, "OpusHead", 8) || p[9] < 1 || p[9] > 2 || p[18] != 0)
            return VF_ERR_FORMAT;
        d->skip = d->preskip = get16(p + 10) / (48000 / OUT_RATE);
        d->dec = opus_decoder_create(OUT_RATE, 1, &err);
        if (!d->dec)
            return VF_ERR_MEMORY;
    }
    if (d->packets < 2) {
        d->packets++;
        return VF_OK;
    }
    if (n < 1)
        return VF_OK;
    got = opus_decode(d->dec, p, (opus_int32)n, d->pcm, MAX_PCM, 0);
    if (got <= 0)
        return VF_OK;                /* a damaged packet: leave it out */
    if (d->skip > 0) {
        off = d->skip < got ? (int)d->skip : got;
        d->skip -= off;
    }
    if (d->end > d->samples && (unsigned long)(got - off) > d->end - d->samples)
        got = off + (int)(d->end - d->samples);     /* the encoder's padding */
    b = (unsigned char *)(d->pcm + off);
    for (i = off; i < got; i++) {    /* little endian, whatever the CPU */
        opus_int16 s = d->pcm[i];
        *b++ = (unsigned char)(s & 255);
        *b++ = (unsigned char)((s >> 8) & 255);
    }
    if (got > off && fwrite(d->pcm + off, 2, got - off, d->out) != (size_t)(got - off))
        return VF_ERR_WRITE;
    d->samples += got - off;
    d->job->ms = (int)(d->samples / (OUT_RATE / 1000));
    return VF_OK;
}

int vf_decode(const char *ogg, const char *wav, vf_job *job)
{
    FILE *in = NULL;
    decoder d;
    unsigned char h[27], lace[255];
    unsigned char *pk = NULL;
    unsigned long serial = 0;
    long n = 0, size;
    int rc = VF_OK, first = 1, i, drop = 0;

    memset(&d, 0, sizeof(d));
    d.job = job;
    in = fopen(ogg, "rb");
    d.out = in ? fopen(wav, "wb") : NULL;
    if (!d.out) { rc = VF_ERR_OPEN; goto end; }
    size = file_size(in);
    pk = (unsigned char *)malloc(MAX_PACKET);
    d.pcm = (opus_int16 *)malloc(MAX_PCM * 2);
    if (!pk || !d.pcm) { rc = VF_ERR_MEMORY; goto end; }
    if (!wav_header(d.out, 0)) { rc = VF_ERR_WRITE; goto end; }

    while (fread(h, 1, 27, in) == 27) {
        if (memcmp(h, "OggS", 4) || h[4] != 0)
            break;                                   /* lost sync: keep what we have */
        if (fread(lace, 1, h[26], in) != h[26])
            break;
        if (first) serial = get32(h + 14);
        first = 0;
        if (get32(h + 14) != serial) {               /* another stream: skip its page */
            long skip = 0;
            for (i = 0; i < h[26]; i++) skip += lace[i];
            if (fseek(in, skip, SEEK_CUR)) break;
            continue;
        }
        if ((h[5] & 4) && get32(h + 10) == 0 && get32(h + 6) / 3 > (unsigned long)d.preskip)
            d.end = get32(h + 6) / 3 - d.preskip;
        if (!(h[5] & 1)) { n = 0; drop = 0; }        /* not a continued packet */
        for (i = 0; i < h[26]; i++) {
            if (job->cancel) { rc = VF_CANCELLED; goto end; }
            if (n + lace[i] > MAX_PACKET) { drop = 1; n = 0; }
            if (fread(pk + n, 1, lace[i], in) != lace[i]) goto done;
            n += lace[i];
            if (lace[i] < 255) {
                if (!drop) rc = dec_packet(&d, pk, n);
                if (rc) goto end;
                n = 0;
                drop = 0;
            }
        }
        if (size > 0) job->permille = (int)(ftell(in) / (size / 1000 + 1));
    }
done:
    if (d.packets < 2 || !d.samples) { rc = VF_ERR_FORMAT; goto end; }
    fseek(d.out, 0, SEEK_SET);
    if (!wav_header(d.out, d.samples * 2)) rc = VF_ERR_WRITE;
end:
    if (d.dec) opus_decoder_destroy(d.dec);
    if (d.out && fclose(d.out) && !rc) rc = VF_ERR_WRITE;
    if (in) fclose(in);
    free(pk);
    free(d.pcm);
    if (!rc) job->permille = 1000;
    return rc;
}

/* ---------------------------------------------------------------- encode */

typedef struct {
    FILE *out;
    unsigned long crc[256];
    unsigned long granule, seq;
    int count;
    long len;
    unsigned char lace[255];
    unsigned char body[PAGE_PACKETS * ENC_PACKET];
} pager;

static void crc_init(pager *g)
{
    int i, k;
    for (i = 0; i < 256; i++) {
        unsigned long r = (unsigned long)i << 24;
        for (k = 0; k < 8; k++)
            r = ((r << 1) ^ ((r & 0x80000000UL) ? 0x04c11db7UL : 0)) & 0xffffffffUL;
        g->crc[i] = r;
    }
}

static unsigned long crc_add(const pager *g, unsigned long c, const unsigned char *p, long n)
{
    while (n-- > 0)
        c = ((c << 8) ^ g->crc[((c >> 24) ^ *p++) & 255]) & 0xffffffffUL;
    return c;
}

static int page_out(pager *g, int flags)
{
    unsigned char h[27];
    unsigned long c;
    memcpy(h, "OggS", 4);
    h[4] = 0;
    h[5] = (unsigned char)flags;
    put32(h + 6, g->granule); put32(h + 10, 0);
    put32(h + 14, 0x4f505553UL);
    put32(h + 18, g->seq++);
    put32(h + 22, 0);
    h[26] = (unsigned char)g->count;
    c = crc_add(g, 0, h, 27);
    c = crc_add(g, c, g->lace, g->count);
    c = crc_add(g, c, g->body, g->len);
    put32(h + 22, c);
    if (fwrite(h, 1, 27, g->out) != 27 ||
        fwrite(g->lace, 1, g->count, g->out) != (size_t)g->count ||
        fwrite(g->body, 1, g->len, g->out) != (size_t)g->len)
        return VF_ERR_WRITE;
    g->count = 0;
    g->len = 0;
    return VF_OK;
}

static void add_packet(pager *g, const unsigned char *p, int n)
{
    memcpy(g->body + g->len, p, n);
    g->len += n;
    while (n >= 255) { g->lace[g->count++] = 255; n -= 255; }
    g->lace[g->count++] = (unsigned char)n;
}

/* Finds fmt and data; leaves the file at the first sample. */
static int wav_open(FILE *f, long size, long *rate, int *ch, long *bytes)
{
    unsigned char h[16];
    int fmt = 0;
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
        return VF_ERR_FORMAT;
    while (fread(h, 1, 8, f) == 8) {
        unsigned long n = get32(h + 4);
        long left = size - ftell(f);
        if (!memcmp(h, "data", 4)) {
            /* a recorder that was cut off leaves 0 or too much here */
            *bytes = (n == 0 || n > (unsigned long)left) ? left : (long)n;
            return fmt ? VF_OK : VF_ERR_FORMAT;
        }
        if (n > (unsigned long)left)
            return VF_ERR_FORMAT;
        if (!memcmp(h, "fmt ", 4)) {
            if (n < 16 || fread(h, 1, 16, f) != 16)
                return VF_ERR_FORMAT;
            *ch = get16(h + 2);
            *rate = (long)get32(h + 4);
            if (get16(h) != 1 || get16(h + 14) != 16 || *ch < 1 || *ch > 2 ||
                *rate < 8000 || *rate > 48000)
                return VF_ERR_FORMAT;
            fmt = 1;
            n -= 16;
        }
        if (fseek(f, (long)(n + (n & 1)), SEEK_CUR))
            return VF_ERR_FORMAT;
    }
    return VF_ERR_FORMAT;
}

typedef struct {
    FILE *f;
    int ch;
    long left;               /* bytes of samples not read yet */
    int pos, have;           /* frames in buf */
    unsigned char buf[4096];
} reader;

static int next_sample(reader *r, int *s)
{
    const unsigned char *p;
    int fb = 2 * r->ch;
    if (r->pos >= r->have) {
        long want = r->left < (long)sizeof(r->buf) ? r->left : (long)sizeof(r->buf);
        want = (long)fread(r->buf, 1, want, r->f);
        r->left = want ? r->left - want : 0;
        r->have = (int)(want / fb);
        r->pos = 0;
        if (!r->have) return 0;
    }
    p = r->buf + fb * r->pos++;
    *s = (opus_int16)get16(p);
    if (r->ch == 2) *s = (*s + (opus_int16)get16(p + 2)) / 2;
    return 1;
}

int vf_encode(const char *wav, const char *ogg, vf_job *job)
{
    static const char vendor[] = "opus-symbian-s60";
    FILE *in = NULL;
    OpusEncoder *enc = NULL;
    pager *g = NULL;
    reader *r = NULL;
    unsigned char h[32], pkt[ENC_PACKET];
    opus_int16 pcm[320];                 /* 20 ms at 16 kHz */
    long rate = 0, bytes = 0, total, phase = 0;
    unsigned long in16 = 0;              /* real samples at the coding rate */
    int ch = 1, crate, frame, look = 0, err, rc, a = 0, b = 0, more, i, n, last;

    in = fopen(wav, "rb");
    if (!in) return VF_ERR_OPEN;
    rc = wav_open(in, file_size(in), &rate, &ch, &bytes);
    if (rc) { fclose(in); return rc; }
    total = bytes / 1000 + 1;
    crate = rate == 8000 ? 8000 : OUT_RATE;      /* anything else is resampled to 16 kHz */
    frame = crate / 50;
    g = (pager *)malloc(sizeof(pager));
    r = (reader *)malloc(sizeof(reader));
    enc = opus_encoder_create(crate, 1, OPUS_APPLICATION_VOIP, &err);
    if (!g || !r || !enc) { rc = VF_ERR_MEMORY; goto end; }
    memset(g, 0, sizeof(pager));
    memset(r, 0, sizeof(reader));
    r->f = in; r->ch = ch; r->left = bytes;
    crc_init(g);
    g->out = fopen(ogg, "wb");
    if (!g->out) { rc = VF_ERR_OPEN; goto end; }
    opus_encoder_ctl(enc, OPUS_SET_BITRATE(crate == 8000 ? 12000 : 20000));
    opus_encoder_ctl(enc, OPUS_SET_COMPLEXITY(1));
    opus_encoder_ctl(enc, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
    opus_encoder_ctl(enc, OPUS_GET_LOOKAHEAD(&look));
    look = look * (48000 / crate);

    memcpy(h, "OpusHead", 8);
    h[8] = 1; h[9] = 1;
    put16(h + 10, look);
    put32(h + 12, crate);
    put16(h + 16, 0);
    h[18] = 0;
    add_packet(g, h, 19);
    if ((rc = page_out(g, 2)) != 0) goto end;
    memcpy(h, "OpusTags", 8);
    put32(h + 8, sizeof(vendor) - 1);
    memcpy(h + 12, vendor, sizeof(vendor) - 1);
    put32(h + 12 + sizeof(vendor) - 1, 0);
    add_packet(g, h, 16 + sizeof(vendor) - 1);
    if ((rc = page_out(g, 0)) != 0) goto end;

    /* linear resampling: phase counts crate units inside one input sample */
    more = next_sample(r, &a);
    b = a;
    if (more && !next_sample(r, &b)) b = a;
    last = !more;
    if (last) { rc = VF_ERR_FORMAT; goto end; }
    n = 0;
    while (!last) {
        if (job->cancel) { rc = VF_CANCELLED; goto end; }
        for (i = 0; i < frame; i++) {
            if (!more) { pcm[i] = 0; continue; }
            pcm[i] = (opus_int16)(a + (b - a) * (phase >> 3) / (crate >> 3));
            in16++;
            phase += rate;
            while (phase >= crate && more) {
                phase -= crate;
                a = b;
                more = next_sample(r, &b);
            }
        }
        g->granule += 960;
        /* the lookahead must be flushed: go on until the padding covers it */
        last = !more && g->granule >= in16 * (48000 / crate) + look;
        if (last) g->granule = in16 * (48000 / crate) + look;
        i = opus_encode(enc, pcm, frame, pkt, ENC_PACKET);
        if (i < 0) { rc = VF_ERR_CODEC; goto end; }
        add_packet(g, pkt, i);
        if (last || ++n == PAGE_PACKETS) {
            if ((rc = page_out(g, last ? 4 : 0)) != 0) goto end;
            n = 0;
        }
        job->ms = (int)(in16 / (crate / 1000));
        job->permille = (int)((bytes - r->left) / total);
    }
end:
    if (enc) opus_encoder_destroy(enc);
    if (g && g->out && fclose(g->out) && !rc) rc = VF_ERR_WRITE;
    fclose(in);
    free(g);
    free(r);
    if (!rc) job->permille = 1000;
    return rc;
}
