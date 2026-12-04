#include "PluginEditor.h"

void LunyxVoiceMidiEditor::addCombo (const char* id, const char* label)
{
    auto* prm = dynamic_cast<juce::AudioParameterChoice*> (proc.apvts.getParameter (id));
    jassert (prm != nullptr);

    auto l = std::make_unique<juce::Label>();
    l->setText (label, juce::dontSendNotification);
    auto c = std::make_unique<juce::ComboBox>();
    c->addItemList (prm->choices, 1);
    comboAtt.push_back (std::make_unique<juce::ComboBoxParameterAttachment> (*prm, *c));

    addAndMakeVisible (*l);
    addAndMakeVisible (*c);
    rows.push_back ({ l.get(), c.get() });
    labels.push_back (std::move (l));
    combos.push_back (std::move (c));
}

void LunyxVoiceMidiEditor::addSlider (const char* id, const char* label)
{
    auto* prm = proc.apvts.getParameter (id);
    jassert (prm != nullptr);

    auto l = std::make_unique<juce::Label>();
    l->setText (label, juce::dontSendNotification);
    auto s = std::make_unique<juce::Slider> (juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
    sliderAtt.push_back (std::make_unique<juce::SliderParameterAttachment> (*prm, *s));

    addAndMakeVisible (*l);
    addAndMakeVisible (*s);
    rows.push_back ({ l.get(), s.get() });
    labels.push_back (std::move (l));
    sliders.push_back (std::move (s));
}

void LunyxVoiceMidiEditor::addToggle (const char* id, const char* label)
{
    auto* prm = proc.apvts.getParameter (id);
    jassert (prm != nullptr);

    auto t = std::make_unique<juce::ToggleButton> (label);
    toggleAtt.push_back (std::make_unique<juce::ButtonParameterAttachment> (*prm, *t));

    addAndMakeVisible (*t);
    rows.push_back ({ nullptr, t.get() });
    toggles.push_back (std::move (t));
}

LunyxVoiceMidiEditor::LunyxVoiceMidiEditor (LunyxVoiceMidiProcessor& p)
    : AudioProcessorEditor (p), proc (p)
{
    addCombo  ("mode",    "Mode");
    addCombo  ("root",    "Root");
    addCombo  ("scale",   "Scale");
    addToggle ("snap",    "Snap to scale (off = continuous pitch bend)");
    addSlider ("gate",    "Gate");
    addSlider ("octave",  "Octave");
    addSlider ("bend",    "Bend range");
    addSlider ("dyncc",   "Dynamics CC");
    addSlider ("pitchch", "Pitch channel");
    addSlider ("kick",    "Kick note");
    addSlider ("snare",   "Snare note");
    addSlider ("hat",     "Hat note");
    addSlider ("drumch",  "Drum channel");

    if (proc.wrapperType == juce::AudioProcessor::wrapperType_Standalone)
    {
        midiOutLabel.setText ("MIDI out", juce::dontSendNotification);
        addAndMakeVisible (midiOutLabel);
        addAndMakeVisible (midiOutBox);

        midiOutBox.addItem ("None", 1);
       #if ! JUCE_WINDOWS
        midiOutBox.addItem ("Virtual port: Lunyx Voice MIDI", 2);
       #endif
        devices = juce::MidiOutput::getAvailableDevices();
        for (int i = 0; i < devices.size(); ++i)
            midiOutBox.addItem (devices[i].name, 10 + i);
        midiOutBox.setSelectedId (1, juce::dontSendNotification);

        midiOutBox.onChange = [this]
        {
            const int id = midiOutBox.getSelectedId();
            std::unique_ptr<juce::MidiOutput> o;

           #if ! JUCE_WINDOWS
            if (id == 2)
                o = juce::MidiOutput::createNewDevice ("Lunyx Voice MIDI");
           #endif
            if (id >= 10 && (id - 10) < devices.size())
                o = juce::MidiOutput::openDevice (devices[id - 10].identifier);

            proc.setDirectMidiOutput (std::move (o));
        };

        rows.push_back ({ &midiOutLabel, &midiOutBox });
    }

    noteLabel.setJustificationType (juce::Justification::centred);
    noteLabel.setFont (juce::FontOptions (22.0f));
    addAndMakeVisible (noteLabel);

    setSize (460, (int) rows.size() * 28 + 80);
    startTimerHz (20);
}

void LunyxVoiceMidiEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff15171c));
}

void LunyxVoiceMidiEditor::resized()
{
    auto area = getLocalBounds().reduced (12);
    noteLabel.setBounds (area.removeFromBottom (44));

    for (auto& [label, comp] : rows)
    {
        auto row = area.removeFromTop (24);
        if (label != nullptr)
        {
            label->setBounds (row.removeFromLeft (120));
            comp->setBounds (row);
        }
        else
        {
            comp->setBounds (row);
        }
        area.removeFromTop (4);
    }
}

void LunyxVoiceMidiEditor::timerCallback()
{
    const int n = proc.displayNote.load();
    noteLabel.setText (n < 0 ? juce::String ("--")
                             : juce::MidiMessage::getMidiNoteName (n, true, true, 3),
                       juce::dontSendNotification);
}
