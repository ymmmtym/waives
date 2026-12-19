#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1b2b33 };
    const juce::Colour backgroundBottom { 0xff0b1116 };
    const juce::Colour accent           { 0xff54c8d8 };
    const juce::Colour accentWarm       { 0xffd8a854 };
    const juce::Colour accentDim        { 0xff2d6c76 };
    const juce::Colour textPrimary      { 0xffeaf5f7 };
    const juce::Colour textSecondary    { 0xff8ba3a9 };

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
        { ParamIDs::rate,      "RATE",      "Rate",      "Speed of the harmonic modulation." },
        { ParamIDs::depth,     "DEPTH",     "Depth",     "How far each band falls at the bottom of the cycle." },
        { ParamIDs::crossover, "CROSSOVER", "Crossover", "Split point between the low and high bands." },
        { ParamIDs::stereo,    "STEREO",    "Stereo",    "Phase offset between left and right." },
        { ParamIDs::mix,       "MIX",       "Mix",       "Blend between dry input and modulated signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 5,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> meterArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        return area.removeFromBottom (66).removeFromLeft (320);
    }
}

MyFirstHarmonicTremoloAudioProcessorEditor::MyFirstHarmonicTremoloAudioProcessorEditor (
        MyFirstHarmonicTremoloAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (720, 420, 1200, 800);

    titleLabel.setText ("MyFirstHarmonicTremolo", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.5f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    for (auto* label : { &lowLabel, &highLabel })
    {
        label->setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        label->setColour (juce::Label::textColourId, textSecondary);
        label->setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (*label);
    }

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

        // Double click returns the knob to the parameter's own default, so the
        // shortcut and the session state can never disagree.
        if (auto* parameter = apvts.getParameter (spec.parameterID))
            knob.slider.setDoubleClickReturnValue (
                true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

        addAndMakeVisible (knob.label);
        addAndMakeVisible (knob.slider);

        attachments[index] = std::make_unique<SliderAttachment> (apvts, spec.parameterID,
                                                                 knob.slider);
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (720, 420);
    startTimerHz (30);
}

MyFirstHarmonicTremoloAudioProcessorEditor::~MyFirstHarmonicTremoloAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstHarmonicTremoloAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto area = meterArea (getLocalBounds());
    area.removeFromTop (14);

    g.setColour (textSecondary.withAlpha (0.35f));
    g.drawRoundedRectangle (area.toFloat(), 4.0f, 1.0f);

    drawMeters (g, area.reduced (6));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 82, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstHarmonicTremoloAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (66);
    auto meterColumn = footer.removeFromLeft (320);
    lowLabel.setBounds (meterColumn.removeFromTop (14));
    meterColumn.removeFromTop (14);
    highLabel.setBounds (meterColumn.removeFromTop (14));
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    infoLabel.setBounds (area.removeFromTop (22));

    // One row of five knobs.
    const auto cellWidth = area.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = juce::Rectangle<int> (area.getX() + (int) index * cellWidth,
                                          area.getY(),
                                          cellWidth,
                                          area.getHeight()).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstHarmonicTremoloAudioProcessorEditor::timerCallback()
{
    const auto low = processorRef.getCurrentLowGain();
    const auto high = processorRef.getCurrentHighGain();

    lowDisplay  += (low - lowDisplay) * 0.35f;
    highDisplay += (high - highDisplay) * 0.35f;

    updateInfoLabel();
    repaint (meterArea (getLocalBounds()));
}

void MyFirstHarmonicTremoloAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);

    lowLabel.setText ("LOW   " + juce::String (lowDisplay, 2), juce::dontSendNotification);
    highLabel.setText ("HIGH  " + juce::String (highDisplay, 2), juce::dontSendNotification);
}

void MyFirstHarmonicTremoloAudioProcessorEditor::drawMeters (juce::Graphics& g,
                                                             juce::Rectangle<int> area) const
{
    const auto rowHeight = area.getHeight() / 2;

    auto lowRow  = area.removeFromTop (rowHeight).reduced (0, 3);
    auto highRow = area.reduced (0, 3);

    for (auto row : { lowRow, highRow })
    {
        g.setColour (accentDim.withAlpha (0.4f));
        g.fillRoundedRectangle (row.toFloat(), 3.0f);
    }

    const auto drawBar = [&g] (juce::Rectangle<int> row, float gain, juce::Colour colour)
    {
        const auto proportion = juce::jlimit (0.0f, 1.0f, gain);

        if (proportion > 0.0f)
        {
            auto filled = row.toFloat();
            filled.setWidth (filled.getWidth() * proportion);
            g.setColour (colour);
            g.fillRoundedRectangle (filled, 3.0f);
        }
    };

    drawBar (lowRow, lowDisplay, accent);
    drawBar (highRow, highDisplay, accentWarm);
}
