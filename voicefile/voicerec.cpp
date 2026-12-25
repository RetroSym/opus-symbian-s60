/* voicerec.cpp: see voicerec.h. */
#include "voicerec.h"

CVoiceRec* CVoiceRec::NewL(const TDesC& aFile, TInt aRate)
{
    CVoiceRec* self = new (ELeave) CVoiceRec(aRate == 8000 ? 8000 : 16000);
    CleanupStack::PushL(self);
    self->ConstructL(aFile);
    CleanupStack::Pop(self);
    return self;
}

void CVoiceRec::ConstructL(const TDesC& aFile)
{
    User::LeaveIfError(iFs.Connect());
    User::LeaveIfError(iFile.Replace(iFs, aFile, EFileWrite));
    User::LeaveIfError(Header());
    iIn = CMdaAudioInputStream::NewL(*this);
    iSettings.Query();
    iSettings.iSampleRate = iRate == 8000 ? TMdaAudioDataSettings::ESampleRate8000Hz
                                          : TMdaAudioDataSettings::ESampleRate16000Hz;
    iSettings.iChannels = TMdaAudioDataSettings::EChannelsMono;
    iSettings.iFlags = TMdaAudioDataSettings::ENoNetworkRouting;
    iIn->SetPriority(EMdaPriorityMax, EMdaPriorityPreferenceTimeAndQuality);
    iIn->Open(&iSettings);
}

CVoiceRec::~CVoiceRec()
{
    Stop();
    delete iIn;
    iFile.Close();
    iFs.Close();
}

static void Put32(TUint8* p, TUint v)
{
    p[0] = (TUint8)v; p[1] = (TUint8)(v >> 8); p[2] = (TUint8)(v >> 16); p[3] = (TUint8)(v >> 24);
}

TInt CVoiceRec::Header()
{
    TBuf8<44> h;
    h.SetLength(44);
    TUint8* p = (TUint8*)h.Ptr();
    Mem::Copy(p, "RIFF", 4);
    Mem::Copy(p + 8, "WAVEfmt ", 8);
    Put32(p + 4, 36 + iBytes);
    Put32(p + 16, 16);
    Put32(p + 20, 0x00010001);       /* PCM, one channel */
    Put32(p + 24, iRate);
    Put32(p + 28, iRate * 2);
    Put32(p + 32, 0x00100002);       /* 2 bytes a frame, 16 bits */
    Mem::Copy(p + 36, "data", 4);
    Put32(p + 40, iBytes);
    return iFile.Write(0, h);
}

void CVoiceRec::Stop()
{
    if (iState >= 2)
        return;
    iState = 2;                      /* first: Stop() calls back */
    if (iIn)
        iIn->Stop();
    TInt err = Header();
    if (err == KErrNone)
        err = iFile.Flush();
    if (err != KErrNone && iError == KErrNone)
        iError = err;
}

void CVoiceRec::Fail(TInt aError)
{
    if (iState >= 2)
        return;
    iError = aError;
    Stop();                          /* what was recorded so far stays usable */
    iState = 3;
}

void CVoiceRec::Read()
{
    iBuf.SetLength(0);
    TRAPD(err, iIn->ReadL(iBuf));
    if (err != KErrNone)
        Fail(err);
}

void CVoiceRec::MaiscOpenComplete(TInt aError)
{
    if (iState != 0)
        return;
    if (aError == KErrNone) {
        TRAP(aError, iIn->SetAudioPropertiesL(iSettings.iSampleRate, iSettings.iChannels));
    }
    if (aError != KErrNone) {
        Fail(aError);
        return;
    }
    iIn->SetGain(iIn->MaxGain());
    iState = 1;
    Read();
}

void CVoiceRec::MaiscBufferCopied(TInt aError, const TDesC8& aBuffer)
{
    if (iState != 1)
        return;
    if (aError == KErrNone)
        aError = iFile.Write(44 + iBytes, aBuffer);
    if (aError != KErrNone) {
        Fail(aError);
        return;
    }
    iBytes += aBuffer.Length();
    const TUint8* p = aBuffer.Ptr();
    for (TInt i = 0; i + 1 < aBuffer.Length(); i += 2) {
        TInt s = (TInt16)(p[i] | (p[i + 1] << 8));
        if (s < 0) s = -s;
        if (s > iPeak) iPeak = s;
    }
    Read();
}

void CVoiceRec::MaiscRecordComplete(TInt aError)
{
    if (iState == 1)                 /* not ours: a phone call took the microphone */
        Fail(aError == KErrNone ? KErrAbort : aError);
}
