#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff202a26 };
    const juce::Colour backgroundBottom { 0xff0d1310 };
    const juce::Colour accent           { 0xff7fd6a8 };
    const juce::Colour accentDim        { 0xff3f6b55 };
    const juce::Colour warning          { 0xffd6a87f };
    const juce::Colour textPrimary      { 0xffe9f2ec };
    const juce::Colour textSecondary    { 0xff8d9c93 };

    constexpr float maximumGainDb = 30.0f;
    constexpr float minimumLevelDb = -60.0f;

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
        { ParamIDs::target,  "TARGET",   "Target",   "Level the leveler aims for, in dBFS RMS." },
        { ParamIDs::maxGain, "MAX GAIN", "Max Gain", "Largest boost or cut the leveler may apply." },
        { ParamIDs::gate,    "GATE",     "Gate",     "Below this level the gain holds still." },
        { ParamIDs::attack,  "ATTACK",   "Attack",   "How quickly the gain comes down when the signal gets louder." },
        { ParamIDs::release, "RELEASE",  "Release",  "How quickly the gain comes back up when the signal gets quieter." },
        { ParamIDs::mix,     "MIX",      "Mix",      "Blend between the dry input and the level-matched signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 6,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> meterArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        return area.removeFromBottom (70).removeFromLeft (320);
    }
}

MyFirstAutoGainAudioProcessorEditor::MyFirstAutoGainAudioProcessorEditor (
        MyFirstAutoGainAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (700, 420, 1200, 800);

    titleLabel.setText ("MyFirstAutoGain", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setText ("RMS level matcher", juce::dontSendNotification);
    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.6f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    meterLabel.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
    meterLabel.setColour (juce::Label::textColourId, textSecondary);
    meterLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (meterLabel);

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
    setSize (700, 420);
    startTimerHz (30);
}

MyFirstAutoGainAudioProcessorEditor::~MyFirstAutoGainAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstAutoGainAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto meter = meterArea (getLocalBounds());
    meter.removeFromTop (16);
    drawMeters (g, meter);

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 86, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstAutoGainAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (70);
    auto meterColumn = footer.removeFromLeft (320);
    meterLabel.setBounds (meterColumn.removeFromTop (16));
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    infoLabel.setBounds (area.removeFromTop (22));

    // Three columns, two rows.
    constexpr int columns = 3;
    const auto rows = (int) (knobs.size() + columns - 1) / columns;
    const auto cellWidth = area.getWidth() / columns;
    const auto cellHeight = area.getHeight() / rows;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto column = (int) index % columns;
        const auto row = (int) index / columns;

        auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                          area.getY() + row * cellHeight,
                                          cellWidth, cellHeight).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstAutoGainAudioProcessorEditor::timerCallback()
{
    gainDisplay = processorRef.getCurrentGainDb();
    levelDisplay = processorRef.getInputLevelDb();

    updateInfoLabel();
    repaint (meterArea (getLocalBounds()));
}

void MyFirstAutoGainAudioProcessorEditor::updateInfoLabel()
{
    infoLabel.setText (juce::String ("IN ") + juce::String (levelDisplay, 1) + " dBFS   "
                           + "GAIN " + (gainDisplay >= 0.0f ? "+" : "")
                           + juce::String (gainDisplay, 1) + " dB",
                       juce::dontSendNotification);

    meterLabel.setText (juce::String ("GAIN ") + (gainDisplay >= 0.0f ? "+" : "")
                            + juce::String (gainDisplay, 1) + " dB",
                        juce::dontSendNotification);
}

void MyFirstAutoGainAudioProcessorEditor::drawMeters (juce::Graphics& g,
                                                      juce::Rectangle<int> area) const
{
    if (area.isEmpty())
        return;

    auto gainBar = area.removeFromTop (22).toFloat();

    // The gain bar is centred on 0 dB so boost and cut read at a glance.
    const auto centre = gainBar.getCentreX();
    const auto halfWidth = gainBar.getWidth() * 0.5f;
    const auto gainX = juce::jlimit (gainBar.getX(), gainBar.getRight(),
                                     centre + juce::jlimit (-1.0f, 1.0f,
                                                            gainDisplay / maximumGainDb) * halfWidth);

    g.setColour (textSecondary.withAlpha (0.25f));
    g.fillRoundedRectangle (gainBar, 4.0f);

    auto filled = juce::Rectangle<float> (juce::jmin (centre, gainX), gainBar.getY(),
                                          std::abs (gainX - centre), gainBar.getHeight());

    g.setColour (gainDisplay >= 0.0f ? accent : warning);
    g.fillRoundedRectangle (filled, 3.0f);

    g.setColour (textPrimary.withAlpha (0.6f));
    g.drawVerticalLine ((int) centre, gainBar.getY() - 2.0f, gainBar.getBottom() + 2.0f);

    auto levelBar = area.removeFromBottom (10).toFloat();
    const auto levelProportion = juce::jlimit (0.0f, 1.0f,
                                               (levelDisplay - minimumLevelDb)
                                                   / -minimumLevelDb);

    g.setColour (textSecondary.withAlpha (0.25f));
    g.fillRoundedRectangle (levelBar, 3.0f);

    g.setColour (accentDim.brighter (0.4f));
    g.fillRoundedRectangle (levelBar.withWidth (levelBar.getWidth() * levelProportion), 3.0f);
}
