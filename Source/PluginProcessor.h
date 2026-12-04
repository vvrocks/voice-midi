#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <array>
#include <atomic>
#include <memory>
#include <vector>
#include "PitchTracker.h"
#include "BeatClassifier.h"

class LunyxVoiceMidiProcessor : public juce::AudioProcessor
{
public:
    LunyxVoiceMidiProcessor();
    ~LunyxVoiceMidiProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Lunyx Voice MIDI"; }
    bool acceptsMidi() const override  { return false; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // Standalone only: JUCE's standalone wrapper doesn't route plugin MIDI to a port,
    // so the processor can own one (virtual port on macOS/Linux, hardware/loopMIDI on Windows).
    void setDirectMidiOutput (std::unique_ptr<juce::MidiOutput> newOutput);

    juce::AudioProcessorValueTreeState apvts;
    std::atomic<int> displayNote { -1 };

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    // events
    void noteOn  (int ch, int note, int vel, int pos);
    void noteOff (int ch, int note, int pos);
    void scheduleOff (int ch, int note, int64_t due, int pos);
    void flushPendingOffs (int numSamples);

    // analysis
    void pitchStep (int pos);
    void onsetStep (float x, int pos);
    int  quantise (float midiNote) const;
    void startOrSwitchNote (int newNote, int vel, int pos);
    void endPitchNote (int pos);
    void sendBend (float semitoneDeviation, int pos);
    void sendDynamics (int pos);

    // cached params (set once per block)
    std::atomic<float> *pMode, *pRoot, *pScale, *pSnap, *pGate, *pOctave, *pBend, *pDynCC,
                       *pPitchCh, *pKick, *pSnare, *pHat, *pDrumCh;
    int modeV = 0, rootV = 0, scaleV = 0, octaveV = 0, bendRangeV = 2, dynCCV = 1,
        pitchChV = 1, drumChV = 10, kickV = 36, snareV = 38, hatV = 42;
    bool snapV = true;
    float gateDb = -42.0f, gateLin = 0.008f;

    // audio state
    double fs = 44100.0;
    static constexpr int ringSize = 1 << 14, ringMask = ringSize - 1;
    std::array<float, ringSize> ring {};
    std::vector<float> scratch;
    int64_t writeCount = 0, clock = 0;
    int hop = 512, hopCounter = 0;
    float rmsDb = -120.0f;

    PitchTracker tracker;
    BeatClassifier classifier;

    // pitch note state
    int curNote = -1, pendingNote = -1, pendingCount = 0, missCount = 0, lastBend = 8192, lastCC = -1;
    int64_t pitchLockUntil = 0;

    // onset state
    float fastEnv = 0.0f, slowEnv = 0.0f, fastRel = 0.99f, slowCoef = 0.001f, capPeak = 0.0f;
    bool capturing = false;
    int64_t capStart = 0, refractoryUntil = 0;
    std::array<float, BeatClassifier::fftSize> seg {};

    struct PendingOff { int ch = 0, note = 0; int64_t due = 0; bool used = false; };
    std::array<PendingOff, 32> pendingOffs {};

    juce::MidiBuffer* out = nullptr;

    juce::SpinLock outLock;
    std::unique_ptr<juce::MidiOutput> directOut;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LunyxVoiceMidiProcessor)
};
