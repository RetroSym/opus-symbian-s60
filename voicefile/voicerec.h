/* voicerec.h: microphone -> 16-bit mono WAV file, for voice messages. */
#ifndef TG_VOICEREC_H
#define TG_VOICEREC_H
#include <e32base.h>
#include <f32file.h>
#include <mdaaudioinputstream.h>
#include <mda/common/audio.h>

class CVoiceRec : public CBase, public MMdaAudioInputStreamCallback
{
public:
    static CVoiceRec* NewL(const TDesC& aFile, TInt aRate);
    ~CVoiceRec();
    void Stop();             /* ends the recording and completes the WAV header */
    TInt Ms() const { return iBytes / (iRate / 500); }

    TInt iState;             /* 0 opening, 1 recording, 2 stopped, 3 failed */
    TInt iError;
    TInt iPeak;              /* loudest sample since it was last read */

    void MaiscOpenComplete(TInt aError);
    void MaiscBufferCopied(TInt aError, const TDesC8& aBuffer);
    void MaiscRecordComplete(TInt aError);

private:
    CVoiceRec(TInt aRate) : iRate(aRate) {}
    void ConstructL(const TDesC& aFile);
    void Read();
    void Fail(TInt aError);
    TInt Header();

    CMdaAudioInputStream* iIn;
    TMdaAudioDataSettings iSettings;
    RFs iFs;
    RFile iFile;
    TInt iRate;
    TInt iBytes;
    TBuf8<4096> iBuf;
};

#endif
