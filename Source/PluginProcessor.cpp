#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    // bit n set = interval n (semitones above root) belongs to the scale
    const int kScaleMasks[] = { 0xFFF, 0xAB5, 0x5AD, 0x295, 0x4A9, 0x6AD };
}

juce::AudioProcessorValueTreeState::ParameterLayout LunyxVoiceMidiProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;

    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "mode", 1 }, "Mode",
                                                   StringArray { "Pitch", "Beatbox", "Both" }, 0));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "root", 1 }, "Root",
                                                   StringArray { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }, 0));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "scale", 1 }, "Scale",
                                                   StringArray { "Chromatic", "Major", "Minor", "Pentatonic Major", "Pentatonic Minor", "Dorian" }, 0));
    l.add (std::make_unique<AudioParameterBool>   (ParameterID { "snap", 1 }, "Snap to Scale (off = pitch bend)", true));
    l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "gate", 1 }, "Gate (dB)",
                                                   NormalisableRange<float> (-70.0f, -10.0f, 0.5f), -42.0f));
    l.add (std::make_unique<AudioParameterInt>    (ParameterID { "octave", 1 }, "Octave Shift", -3, 3, 0));
    l.add (std::make_unique<AudioParameterInt>    (ParameterID { "bend", 1 }, "Bend Range (st, 0 = off)", 0, 24, 2));
    l.add (std::make_unique<AudioParameterInt>    (ParameterID { "dyncc", 1 }, "Dynamics CC (0 = off)", 0, 127, 1));
    l.add (std::make_unique<AudioParameterInt>    (ParameterID { "pitchch", 1 }, "Pitch Channel", 1, 16, 1));
    l.add (std::make_unique<AudioParameterInt>    (ParameterID { "kick", 1 }, "Kick Note", 0, 127, 36));
    l.add (std::make_unique<AudioParameterInt>    (ParameterID { "snare", 1 }, "Snare Note", 0, 127, 38));
    l.add (std::make_unique<AudioParameterInt>    (ParameterID { "hat", 1 }, "Hat Note", 0, 127, 42));
    l.add (std::make_unique<AudioParameterInt>    (ParameterID { "drumch", 1 }, "Drum Channel", 1, 16, 10));
    return l;
}

LunyxVoiceMidiProcessor::LunyxVoiceMidiProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "STATE", createLayout())
{
    pMode    = apvts.getRawParameterValue ("mode");
    pRoot    = apvts.getRawParameterValue ("root");
    pScale   = apvts.getRawParameterValue ("scale");
    pSnap    = apvts.getRawParameterValue ("snap");
    pGate    = apvts.getRawParameterValue ("gate");
    pOctave  = apvts.getRawParameterValue ("octave");
    pBend    = apvts.getRawParameterValue ("bend");
    pDynCC   = apvts.getRawParameterValue ("dyncc");
    pPitchCh = apvts.getRawParameterValue ("pitchch");
    pKick    = apvts.getRawParameterValue ("kick");
    pSnare   = apvts.getRawParameterValue ("snare");
    pHat     = apvts.getRawParameterValue ("hat");
    pDrumCh  = apvts.getRawParameterValue ("drumch");
}

bool LunyxVoiceMidiProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto in = l.getMainInputChannelSet();
    return ! in.isDisabled() && in == l.getMainOutputChannelSet()
           && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
}

void LunyxVoiceMidiProcessor::prepareToPlay (double sampleRate, int)
{
    fs = sampleRate;
    tracker.prepare (fs);
    classifier.prepare (fs);
    scratch.assign ((size_t) tracker.frameSize(), 0.0f);
    hop = juce::jmax (64, (int) (fs * 0.0116));

    ring.fill (0.0f);
    writeCount = 0; clock = 0; hopCounter = 0;
    fastEnv = slowEnv = 0.0f;
    fastRel  = std::exp (-1.0f / (0.003f * (float) fs));
    slowCoef = 1.0f - std::exp (-1.0f / (0.04f * (float) fs));
    capturing = false; refractoryUntil = 0; pitchLockUntil = 0;
    curNote = -1; pendingNote = -1; pendingCount = 0; missCount = 0; lastBend = 8192; lastCC = -1;
    for (auto& p : pendingOffs) p.used = false;
    displayNote = -1;
}

// ---------------------------------------------------------------- events

void LunyxVoiceMidiProcessor::noteOn (int ch, int note, int vel, int pos)
{
    out->addEvent (juce::MidiMessage::noteOn (ch, note, (juce::uint8) juce::jlimit (1, 127, vel)), pos);
}

void LunyxVoiceMidiProcessor::noteOff (int ch, int note, int pos)
{
    out->addEvent (juce::MidiMessage::noteOff (ch, note), pos);
}

void LunyxVoiceMidiProcessor::scheduleOff (int ch, int note, int64_t due, int pos)
{
    for (auto& p : pendingOffs)
        if (! p.used) { p = { ch, note, due, true }; return; }
    noteOff (ch, note, pos);   // table full: release immediately
}

void LunyxVoiceMidiProcessor::flushPendingOffs (int numSamples)
{
    for (auto& p : pendingOffs)
    {
        if (p.used && p.due < clock + numSamples)
        {
            noteOff (p.ch, p.note, (int) juce::jmax<int64_t> (0, p.due - clock));
            p.used = false;
        }
    }
}

// ---------------------------------------------------------------- pitch

int LunyxVoiceMidiProcessor::quantise (float m) const
{
    const int base = juce::roundToInt (m);
    if (! snapV)
        return juce::jlimit (0, 127, base);

    const int mask = kScaleMasks[scaleV];
    int best = base;
    float bestD = 1.0e9f;
    for (int n = base - 6; n <= base + 6; ++n)
    {
        const int deg = ((n - rootV) % 12 + 12) % 12;
        if ((mask >> deg) & 1)
        {
            const float d = std::abs ((float) n - m);
            if (d < bestD) { bestD = d; best = n; }
        }
    }
    return juce::jlimit (0, 127, best);
}

void LunyxVoiceMidiProcessor::startOrSwitchNote (int newNote, int vel, int pos)
{
    const int old = curNote;
    noteOn (pitchChV, newNote, vel, pos);   // legato: new note first, then release old
    curNote = newNote;
    if (old >= 0)
        noteOff (pitchChV, old, pos);
    pendingNote = -1; pendingCount = 0;
    lastBend = 8192 + 100000;               // force a bend refresh for the new note
    displayNote = newNote;
}

void LunyxVoiceMidiProcessor::endPitchNote (int pos)
{
    if (curNote >= 0)
        noteOff (pitchChV, curNote, pos);
    if (lastBend != 8192)
    {
        out->addEvent (juce::MidiMessage::pitchWheel (pitchChV, 8192), pos);
        lastBend = 8192;
    }
    curNote = -1; pendingNote = -1; pendingCount = 0; missCount = 0;
    displayNote = -1;
}

void LunyxVoiceMidiProcessor::sendBend (float dev, int pos)
{
    if (snapV || bendRangeV <= 0)
        return;

    const float v = juce::jlimit (-1.0f, 1.0f, dev / (float) bendRangeV);
    const int value = juce::jlimit (0, 16383, juce::roundToInt (8192.0f + v * 8191.0f));
    if (std::abs (value - lastBend) >= 16)
    {
        out->addEvent (juce::MidiMessage::pitchWheel (pitchChV, value), pos);
        lastBend = value;
    }
}

void LunyxVoiceMidiProcessor::sendDynamics (int pos)
{
    if (dynCCV <= 0)
        return;

    const int v = juce::jlimit (0, 127, juce::roundToInt (juce::jmap (juce::jlimit (gateDb, -8.0f, rmsDb), gateDb, -8.0f, 0.0f, 127.0f)));
    if (lastCC < 0 || std::abs (v - lastCC) >= 2)
    {
        out->addEvent (juce::MidiMessage::controllerEvent (pitchChV, dynCCV, v), pos);
        lastCC = v;
    }
}

void LunyxVoiceMidiProcessor::pitchStep (int pos)
{
    const int n = tracker.frameSize();
    for (int k = 0; k < n; ++k)
        scratch[(size_t) k] = ring[(size_t) ((writeCount - n + k) & ringMask)];

    double e = 0.0;
    for (int k = n - hop; k < n; ++k)
        e += (double) scratch[(size_t) k] * (double) scratch[(size_t) k];
    rmsDb = 10.0f * std::log10 ((float) (e / hop) + 1.0e-12f);

    const bool locked = (clock + pos) < pitchLockUntil;
    const auto r = tracker.process (scratch.data());
    const bool voiced = r.voiced && r.clarity > 0.8f && rmsDb > gateDb && ! locked;

    if (! voiced)
    {
        pendingNote = -1; pendingCount = 0;
        if (curNote >= 0 && ++missCount >= 3)
            endPitchNote (pos);
        return;
    }
    missCount = 0;

    const float m = 69.0f + 12.0f * std::log2 (r.hz / 440.0f) + 12.0f * (float) octaveV;
    const int   q = quantise (m);
    const int vel = juce::roundToInt (juce::jmap (juce::jlimit (gateDb, -10.0f, rmsDb), gateDb, -10.0f, 30.0f, 127.0f));

    if (curNote < 0)
    {
        if (q == pendingNote) { if (++pendingCount >= 2) startOrSwitchNote (q, vel, pos); }
        else                  { pendingNote = q; pendingCount = 1; }
    }
    else if (q != curNote && std::abs (m - (float) curNote) > 0.6f)
    {
        if (q == pendingNote) { if (++pendingCount >= 2) startOrSwitchNote (q, vel, pos); }
        else                  { pendingNote = q; pendingCount = 1; }
    }
    else
    {
        pendingNote = -1; pendingCount = 0;
    }

    if (curNote >= 0)
    {
        sendBend (m - (float) curNote, pos);
        sendDynamics (pos);
    }
}

// ---------------------------------------------------------------- beatbox

void LunyxVoiceMidiProcessor::onsetStep (float x, int pos)
{
    const float a = std::abs (x);
    fastEnv = a > fastEnv ? a : fastEnv * fastRel;
    slowEnv += (a - slowEnv) * slowCoef;

    const int64_t now = clock + pos;

    if (capturing)
    {
        capPeak = juce::jmax (capPeak, a);

        if (writeCount - capStart >= BeatClassifier::fftSize)
        {
            for (int k = 0; k < BeatClassifier::fftSize; ++k)
                seg[(size_t) k] = ring[(size_t) ((capStart + k) & ringMask)];

            const auto drum = classifier.classify (seg.data());
            const int note = drum == Drum::Kick ? kickV : drum == Drum::Snare ? snareV : hatV;

            const float db  = 20.0f * std::log10 (capPeak + 1.0e-9f);
            const int   vel = juce::roundToInt (juce::jmap (juce::jlimit (-36.0f, -3.0f, db), -36.0f, -3.0f, 40.0f, 127.0f));

            noteOn (drumChV, note, vel, pos);
            scheduleOff (drumChV, note, now + (int64_t) (0.05 * fs), pos);

            refractoryUntil = now + (int64_t) (0.07 * fs);
            if (modeV == 2)
                pitchLockUntil = now + (int64_t) (0.06 * fs);
            capturing = false;
        }
    }
    else if (now >= refractoryUntil && fastEnv > gateLin && fastEnv > slowEnv * 3.0f)
    {
        capturing = true;
        capStart  = writeCount - 1 - 16;     // 16 samples of pre-roll
        capPeak   = fastEnv;
    }
}

// ---------------------------------------------------------------- audio

void LunyxVoiceMidiProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    midi.clear();
    out = &midi;

    const int numSamples = buffer.getNumSamples();

    modeV      = (int) pMode->load();
    rootV      = (int) pRoot->load();
    scaleV     = juce::jlimit (0, 5, (int) pScale->load());
    snapV      = pSnap->load() > 0.5f;
    gateDb     = pGate->load();
    gateLin    = juce::Decibels::decibelsToGain (gateDb);
    octaveV    = (int) pOctave->load();
    bendRangeV = (int) pBend->load();
    dynCCV     = (int) pDynCC->load();
    pitchChV   = (int) pPitchCh->load();
    kickV      = (int) pKick->load();
    snareV     = (int) pSnare->load();
    hatV       = (int) pHat->load();
    drumChV    = (int) pDrumCh->load();

    const bool pitchOn = modeV != 1;
    const bool drumsOn = modeV != 0;

    if (! pitchOn && curNote >= 0)
        endPitchNote (0);

    const float* c0 = buffer.getReadPointer (0);
    const float* c1 = getTotalNumInputChannels() > 1 ? buffer.getReadPointer (1) : nullptr;

    for (int i = 0; i < numSamples; ++i)
    {
        const float x = c1 != nullptr ? 0.5f * (c0[i] + c1[i]) : c0[i];

        ring[(size_t) (writeCount & ringMask)] = x;
        ++writeCount;

        if (drumsOn)
            onsetStep (x, i);

        if (++hopCounter >= hop)
        {
            hopCounter = 0;
            if (pitchOn && writeCount >= tracker.frameSize())
                pitchStep (i);
        }
    }

    flushPendingOffs (numSamples);
    clock += numSamples;

    buffer.clear();   // this is a MIDI generator; keep the audio path silent (no mic feedback)

    if (wrapperType == wrapperType_Standalone && ! midi.isEmpty())
    {
        const juce::SpinLock::ScopedTryLockType lock (outLock);
        if (lock.isLocked() && directOut != nullptr)
            for (const auto meta : midi)
                directOut->sendMessageNow (meta.getMessage());
    }
}

void LunyxVoiceMidiProcessor::setDirectMidiOutput (std::unique_ptr<juce::MidiOutput> newOutput)
{
    const juce::SpinLock::ScopedLockType lock (outLock);
    directOut = std::move (newOutput);
}

// ---------------------------------------------------------------- state / editor

void LunyxVoiceMidiProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, dest);
}

void LunyxVoiceMidiProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessorEditor* LunyxVoiceMidiProcessor::createEditor()
{
    return new LunyxVoiceMidiEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new LunyxVoiceMidiProcessor();
}
