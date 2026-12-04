#pragma once
#include "PluginProcessor.h"
#include <memory>
#include <utility>
#include <vector>

class LunyxVoiceMidiEditor : public juce::AudioProcessorEditor,
                             private juce::Timer
{
public:
    explicit LunyxVoiceMidiEditor (LunyxVoiceMidiProcessor&);
    ~LunyxVoiceMidiEditor() override = default;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    void addCombo  (const char* id, const char* label);
    void addSlider (const char* id, const char* label);
    void addToggle (const char* id, const char* label);

    LunyxVoiceMidiProcessor& proc;

    std::vector<std::unique_ptr<juce::Label>>    labels;
    std::vector<std::unique_ptr<juce::ComboBox>> combos;
    std::vector<std::unique_ptr<juce::Slider>>   sliders;
    std::vector<std::unique_ptr<juce::ToggleButton>> toggles;

    std::vector<std::unique_ptr<juce::ComboBoxParameterAttachment>>  comboAtt;
    std::vector<std::unique_ptr<juce::SliderParameterAttachment>>    sliderAtt;
    std::vector<std::unique_ptr<juce::ButtonParameterAttachment>>    toggleAtt;

    // row order: label (may be null) + control
    std::vector<std::pair<juce::Label*, juce::Component*>> rows;

    juce::Label midiOutLabel, noteLabel;
    juce::ComboBox midiOutBox;
    juce::Array<juce::MidiDeviceInfo> devices;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LunyxVoiceMidiEditor)
};
