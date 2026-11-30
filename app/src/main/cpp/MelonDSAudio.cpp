#include "MelonDSAudio.h"
#include "MicInputOboeCallback.h"
#include "mic_blow.h"
#include "OboeCallback.h"
#include <mutex>
#include <oboe/Oboe.h>

#define MIC_BUFFER_SIZE 2048

namespace {
    // Oboe reports disconnects on a separate thread.
    std::mutex audioOutputMutex;
    std::weak_ptr<MelonDSAndroid::MelonInstance> activeInstance;
    std::shared_ptr<oboe::AudioStream> audioStream;
    MelonDSAndroid::AudioSettings currentAudioSettings;
    bool isAudioRunning = false;
}

std::shared_ptr<oboe::AudioStream> micInputStream;
std::shared_ptr<MicInputOboeCallback> micInputCallback;

std::mutex micBufferMutex;
int actualMicSource = 0;
bool isMicInputEnabled = true;
bool isMicOn = false;
int micBufferReadPos = 0;

namespace MelonDSAndroid
{
    // AUDIO OUTPUT

    static void onAudioOutputDisconnected(oboe::AudioStream* disconnectedStream);
    static void closeAudioOutputStream();

    // Output stream helpers run with audioOutputMutex held.
    static void startAudioOutputStream()
    {
        if (!isAudioRunning || audioStream || !currentAudioSettings.soundEnabled || currentAudioSettings.volume <= 0)
            return;

        oboe::PerformanceMode performanceMode;
        switch (currentAudioSettings.audioLatency) {
            case 0:
                performanceMode = oboe::PerformanceMode::LowLatency;
                break;
            case 1:
                performanceMode = oboe::PerformanceMode::None;
                break;
            case 2:
                performanceMode = oboe::PerformanceMode::PowerSaving;
                break;
            default:
                performanceMode = oboe::PerformanceMode::None;
        }

        auto outputCallback = std::make_shared<OboeCallback>(
            currentAudioSettings.volume, activeInstance, onAudioOutputDisconnected);

        oboe::AudioStreamBuilder streamBuilder;
        streamBuilder.setChannelCount(2);
        streamBuilder.setSampleRate(48000);
        streamBuilder.setFormat(oboe::AudioFormat::I16);
        streamBuilder.setFormatConversionAllowed(true);
        streamBuilder.setDirection(oboe::Direction::Output);
        streamBuilder.setPerformanceMode(performanceMode);
        streamBuilder.setSharingMode(oboe::SharingMode::Shared);
        streamBuilder.setUsage(oboe::Usage::Game);
        // Oboe retains the target of StabilizedCallback as its error callback.
        streamBuilder.setDataCallback(std::make_shared<oboe::StabilizedCallback>(outputCallback.get()));
        streamBuilder.setErrorCallback(outputCallback);

        const auto openResult = streamBuilder.openStream(audioStream);
        if (openResult != oboe::Result::OK) {
            Log(Error, "Failed to open audio output: %s", oboe::convertToText(openResult));
            return;
        }
        audioStream->setPerformanceHintEnabled(true);
        audioStream->setBufferSizeInFrames(std::min(audioStream->getBufferCapacityInFrames(), 2048));
        const auto startResult = audioStream->requestStart();
        if (startResult != oboe::Result::OK) {
            Log(Error, "Failed to start audio output: %s", oboe::convertToText(startResult));
            closeAudioOutputStream();
        }
    }

    static void closeAudioOutputStream()
    {
        auto stream = std::move(audioStream);
        if (stream && stream->getState() < oboe::StreamState::Closing)
            stream->close();
    }

    static void onAudioOutputDisconnected(oboe::AudioStream* disconnectedStream)
    {
        std::lock_guard<std::mutex> lock(audioOutputMutex);
        if (audioStream.get() != disconnectedStream)
            return;

        audioStream.reset();
        startAudioOutputStream();
    }

    // MICROPHONE

    void setupMicInputStream()
    {
        micInputCallback = std::make_shared<MicInputOboeCallback>(MIC_BUFFER_SIZE, micBufferMutex);
        oboe::AudioStreamBuilder micStreamBuilder;
        micStreamBuilder.setChannelCount(1);
        micStreamBuilder.setFramesPerCallback(1024);
        micStreamBuilder.setSampleRate(48000);
        micStreamBuilder.setFormat(oboe::AudioFormat::I16);
        micStreamBuilder.setFormatConversionAllowed(true);
        micStreamBuilder.setDirection(oboe::Direction::Input);
        micStreamBuilder.setInputPreset(oboe::InputPreset::VoiceRecognition);
        micStreamBuilder.setPerformanceMode(oboe::PerformanceMode::None);
        micStreamBuilder.setSharingMode(oboe::SharingMode::Exclusive);
        micStreamBuilder.setUsage(oboe::Usage::Game);
        micStreamBuilder.setDataCallback(micInputCallback);

        oboe::Result micResult = micStreamBuilder.openStream(micInputStream);
        if (micResult != oboe::Result::OK)
        {
            actualMicSource = 1;
            Log(Error, "Failed to init mic audio stream");
            micInputCallback = nullptr;
        }
    }

    void cleanupMicInputStream()
    {
        if (micInputStream)
        {
            micInputStream->requestStop();
            micInputStream->close();

            micInputStream = nullptr;

            std::lock_guard<std::mutex> lock(micBufferMutex);
            micInputCallback = nullptr;
        }
    }

    void startMicStreamIfAllowed()
    {
        if (actualMicSource == 2 && micInputStream && isMicInputEnabled && isMicOn)
            micInputStream->requestStart();
    }

    void userEnableMic()
    {
        isMicInputEnabled = true;
        startMicStreamIfAllowed();
    }

    void userDisableMic()
    {
        isMicInputEnabled = false;
        if (micInputStream)
            micInputStream->requestStop();
    }

    void enableMic()
    {
        isMicOn = true;
        startMicStreamIfAllowed();
    }

    void disableMic()
    {
        isMicOn = false;
        if (micInputStream)
            micInputStream->requestStop();
    }

    int readMic(s16* data, int maxlength)
    {
        int micSource = actualMicSource;
        if (!isMicInputEnabled)
        {
            micSource = 0;
        }

        if (micSource == 0)
        {
            memset(data, 0, maxlength * sizeof(s16));
            return maxlength;
        }

        int micBufferLength;
        s16* micBuffer;

        if (micSource == 2)
        {
            micBufferMutex.lock();
            if (!micInputCallback)
            {
                micBufferMutex.unlock();
                memset(data, 0, maxlength * sizeof(s16));
                return maxlength;
            }
            micBufferLength = MIC_BUFFER_SIZE / sizeof(s16);
            micBuffer = micInputCallback->buffer;
        }
        else
        {
            micBufferLength = sizeof(mic_blow) / sizeof(s16);
            micBuffer = (s16*) &mic_blow[0];
        }

        int readlength = 0;
        while (readlength < maxlength)
        {
            int thislen = maxlength - readlength;
            if ((micBufferReadPos + thislen) > micBufferLength)
                thislen = micBufferLength - micBufferReadPos;

            if (micSource == 2)
            {
                if (thislen > micInputCallback->bufferCount)
                    thislen = micInputCallback->bufferCount;

                micInputCallback->bufferCount -= thislen;
            }

            if (!thislen)
                break;

            memcpy(data, &micBuffer[micBufferReadPos], thislen * sizeof(s16));
            data += thislen;
            micBufferReadPos += thislen;
            if (micBufferReadPos >= micBufferLength)
                micBufferReadPos -= micBufferLength;

            readlength += thislen;
        }

        if (micSource == 2)
            micBufferMutex.unlock();

        return readlength;
    }

    // GENERAL

    void setupAudio(AudioSettings audioSettings, const std::shared_ptr<MelonInstance>& instance)
    {
        std::lock_guard<std::mutex> lock(audioOutputMutex);
        isAudioRunning = false;
        closeAudioOutputStream();
        cleanupMicInputStream();
        activeInstance = instance;
        isMicOn = false;
        actualMicSource = audioSettings.micSource;
        currentAudioSettings = audioSettings;

        if (audioSettings.micSource == 2)
            setupMicInputStream();
    }

    void updateAudioSettings(AudioSettings audioSettings)
    {
        std::lock_guard<std::mutex> lock(audioOutputMutex);
        if (!audioSettings.soundEnabled ||
            currentAudioSettings.audioLatency != audioSettings.audioLatency ||
            currentAudioSettings.volume != audioSettings.volume) {
            closeAudioOutputStream();
        }
        currentAudioSettings = audioSettings;
        startAudioOutputStream();

        int oldMicSource = actualMicSource;
        actualMicSource = audioSettings.micSource;

        if (oldMicSource == 2 && audioSettings.micSource != 2) {
            // No longer using device mic. Destroy stream
            cleanupMicInputStream();
        } else if (oldMicSource != 2 && audioSettings.micSource == 2) {
            // Now using device mic. Setup stream
            setupMicInputStream();
        }
    }

    void cleanupAudio()
    {
        std::lock_guard<std::mutex> lock(audioOutputMutex);
        isAudioRunning = false;
        closeAudioOutputStream();
        activeInstance.reset();
        currentAudioSettings = {};
        cleanupMicInputStream();
    }

    void startAudio()
    {
        std::lock_guard<std::mutex> lock(audioOutputMutex);
        isAudioRunning = true;
        startAudioOutputStream();
        startMicStreamIfAllowed();
    }

    void pauseAudio()
    {
        std::lock_guard<std::mutex> lock(audioOutputMutex);
        isAudioRunning = false;
        // Reopen on resume so Oboe uses the current Android output route.
        closeAudioOutputStream();

        if (micInputStream)
            micInputStream->requestStop();
    }
}
