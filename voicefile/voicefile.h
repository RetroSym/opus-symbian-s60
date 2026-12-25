/* voicefile: Ogg Opus voice messages <-> WAV files. Plain C. */
#ifndef VOICEFILE_H
#define VOICEFILE_H
#ifdef __cplusplus
extern "C" {
#endif
/* Shared with the caller's thread: it reads permille / ms and may set cancel. */
typedef struct {
    volatile int cancel;
    volatile int permille;   /* 0..1000 of the input done */
    volatile int ms;         /* length of the audio written so far */
} vf_job;

#define VF_OK 0
#define VF_ERR_OPEN -1       /* cannot open or create a file */
#define VF_ERR_FORMAT -2     /* not Ogg Opus / not 16-bit PCM WAV */
#define VF_ERR_MEMORY -3
#define VF_ERR_WRITE -4      /* disk full */
#define VF_ERR_CODEC -5
#define VF_CANCELLED -6

int vf_decode(const char *ogg, const char *wav, vf_job *job);   /* 16 kHz mono WAV */
int vf_encode(const char *wav, const char *ogg, vf_job *job);
#ifdef __cplusplus
}
#endif
#endif
