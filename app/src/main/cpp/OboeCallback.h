#ifndef MELONDS_OBOECALLBACK_H
#define MELONDS_OBOECALLBACK_H

#include <oboe/Oboe.h>
#include <fstream>
#include "MelonInstance.h"

class OboeCallback : public oboe::AudioStreamCallback {
private:
    int _volume;
    void (*onDisconnected)(oboe::AudioStream*);
    std::ostream* _recordingStream;
    float audioSampleFrac;
    const std::weak_ptr<MelonDSAndroid::MelonInstance> activeInstance;

public:
    OboeCallback(int volume, std::weak_ptr<MelonDSAndroid::MelonInstance> instance,
                 void (*onDisconnected)(oboe::AudioStream*), std::ostream* recordingStream = nullptr);
    oboe::DataCallbackResult onAudioReady(oboe::AudioStream *stream, void *audioData, int32_t numFrames) override;
    void onErrorAfterClose(oboe::AudioStream* stream, oboe::Result result) override;
    
private:
    int getNumSamplesOut(int len);
};


#endif //MELONDS_OBOECALLBACK_H
