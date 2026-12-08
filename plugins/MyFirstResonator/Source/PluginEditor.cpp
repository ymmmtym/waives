#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff241d33 };
    const juce::Colour backgroundBottom { 0xff0c0912 };
    const juce::Colour accent           { 0xffb58be8 };
    const juce::Colour accentDim        { 0xff4a3a5c };
    const juce::Colour textPrimary      { 0xfff3eef9 };
    const juce::Colour textSecondary    { 0xffa294b3 };

    void styleKnobLabel (juce::Label& label, const juce::String& text)
    {
        label.setText (text, juce::dontSendNotification);
        label.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        label.setColour (juce::Label::textColourId, textSecondary);
        label.setJustificationType (juce::Justification::centred);
    }

    void styleRotary (juce::Slider& slider)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 82, 18);
        slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.2f,
                                    juce::MathConstants<float>::pi * 2.8f,
                                    true);
        slider.setColour (juce::Slider::rotarySliderFillColourId, accent);
        slider.setColour (juce::Slider::rotarySliderOutlineColourId, textSecondary.withAlpha (0.3f));
        slider.setColour (juce::Slider::thumbColourId, textPrimary);
        slider.setColour (juce::Slider::textBoxTextColourId, textPrimary);
        slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    }

    struct KnobSpec
    {
        const char* parameterID;
        const char* label;
        const char* title;
        const char* description;
    };

    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::tune,       "TUNE",       "Tune",       "Fundamental of the resonator bank." },
        { ParamIDs::decay,      "DECAY",      "Decay",      "How long the resonance rings (-60 dB time)." },
        { ParamIDs::damping,    "DAMPING",    "Damping",    "High-frequency loss inside the feedback loop." },
        { ParamIDs::brightness, "BRIGHTNESS", "Brightness", "Level of the second and third partials." },
        { ParamIDs::mix,        "MIX",        "Mix",        "Balance between the dry signal and the resonator." },
        { ParamIDs::output,     "OUTPUT",     "Output",     "Output trim for the wet path." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 6,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> displayArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).removeFromTop (120).reduced (8);
    }

    // 40 Hz .. 8 kHz mapped logarithmically onto the display width.
    float frequencyToX (float hertz, juce::Rectangle<int> area)
    {
        constexpr float lowest  = 40.0f;
        constexpr float highest = 8000.0f;

        const auto position = (float) (std::log2 (juce::jlimit (lowest, highest, hertz) / lowest)
                                       / std::log2 (highest / lowest));

        return (float) area.getX() + position * (float) area.getWidth();
    }
}

MyFirstResonatorAudioProcessorEditor::MyFirstResonatorAudioProcessorEditor (
        MyFirstResonatorAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (640, 420, 1100, 760);

    titleLabel.setText ("MyFirstResonator", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.9f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto& knob = knobs[index];
        const auto& spec = knobSpecs[index];

        styleKnobLabel (knob.label, spec.label);
        styleRotary (knob.slider);

        knob.slider.setComponentID (juce::String (spec.parameterID) + "Slider");
        knob.slider.setTitle (spec.title);
        knob.slider.setDescription (spec.description);
        knob.slider.setTooltip (spec.description);
        knob.slider.setWantsKeyboardFocus (true);

        if (auto* parameter = apvts.getParameter (spec.parameterID))
            knob.slider.setDoubleClickReturnValue (
                true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

        addAndMakeVisible (knob.label);
        addAndMakeVisible (knob.slider);

        attachments[index] = std::make_unique<SliderAttachment> (apvts, spec.parameterID,
                                                                 knob.slider);

        juce::Component::SafePointer<MyFirstResonatorAudioProcessorEditor> safeThis (this);
        knob.slider.onValueChange = [safeThis]
        {
            if (safeThis != nullptr)
                safeThis->repaint (displayArea (safeThis->getLocalBounds()));
        };
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (640, 420);
    startTimerHz (10);
}

MyFirstResonatorAudioProcessorEditor::~MyFirstResonatorAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstResonatorAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto display = displayArea (getLocalBounds());
    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawRoundedRectangle (display.toFloat(), 4.0f, 1.0f);

    drawPartials (g, display.reduced (10));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstResonatorAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (36);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    area.removeFromTop (120 + 8);

    // Six knobs in two rows of three.
    const auto cellWidth  = area.getWidth() / 3;
    const auto cellHeight = area.getHeight() / 2;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto column = (int) index % 3;
        const auto row    = (int) index / 3;

        auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                          area.getY() + row * cellHeight,
                                          cellWidth, cellHeight).reduced (8);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstResonatorAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstResonatorAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto tune = apvts.getRawParameterValue (ParamIDs::tune)->load();
    const auto decay = apvts.getRawParameterValue (ParamIDs::decay)->load();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (tune, 1) + " Hz  |  "
                                 + juce::String (decay, 0) + " ms  |  "
                                 + juce::String (sampleRate / 1000.0, 1) + " kHz"
                           : "not prepared",
                       juce::dontSendNotification);
}

void MyFirstResonatorAudioProcessorEditor::drawPartials (juce::Graphics& g,
                                                         juce::Rectangle<int> area) const
{
    const auto tune = apvts.getRawParameterValue (ParamIDs::tune)->load();
    const auto brightness = apvts.getRawParameterValue (ParamIDs::brightness)->load() * 0.01f;

    const std::array<float, MyFirstResonatorAudioProcessor::numPartials> ratios { 1.0f, 2.0f, 3.0f };
    const std::array<float, MyFirstResonatorAudioProcessor::numPartials> levels {
        1.0f, brightness, brightness * 0.6f
    };

    const auto topStrip    = area.removeFromTop (14);
    const auto bottomStrip = area.removeFromBottom (14);

    for (size_t partial = 0; partial < ratios.size(); ++partial)
    {
        const auto x = frequencyToX (tune * ratios[partial], area);
        const auto level = juce::jlimit (0.0f, 1.0f, levels[partial]);

        g.setColour (accent.withAlpha (0.15f + 0.55f * level));
        g.fillRect (juce::Rectangle<float> (x - 6.0f, (float) area.getY(),
                                            12.0f, (float) area.getHeight() * juce::jmax (0.08f, level)));

        g.setColour (accent.withAlpha (0.9f));
        g.drawVerticalLine ((int) x, (float) area.getY(), (float) area.getBottom());
    }

    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("40 Hz", bottomStrip, juce::Justification::centredLeft);
    g.drawText ("8 kHz", bottomStrip, juce::Justification::centredRight);
    g.drawText ("partials  1 : 2 : 3", topStrip, juce::Justification::centred);
}
