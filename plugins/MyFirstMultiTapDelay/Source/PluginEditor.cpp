#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1b2432 };
    const juce::Colour backgroundBottom { 0xff0c1119 };
    const juce::Colour panel            { 0xff141c28 };
    const juce::Colour accent           { 0xff6f9cff };
    const juce::Colour accentDim        { 0xff3a5686 };
    const juce::Colour textPrimary      { 0xffe8eefc };
    const juce::Colour textSecondary    { 0xff8b9ab4 };

    constexpr int headerHeight    = 56;
    constexpr int tapHeaderHeight = 24;
    constexpr int footerHeight    = 52;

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
        { ParamIDs::tap1Time,  "TIME",  "Tap 1 Time",  "Delay of the first tap." },
        { ParamIDs::tap1Level, "LEVEL", "Tap 1 Level", "Level of the first tap." },
        { ParamIDs::tap1Pan,   "PAN",   "Tap 1 Pan",   "Stereo position of the first tap." },
        { ParamIDs::tap2Time,  "TIME",  "Tap 2 Time",  "Delay of the second tap." },
        { ParamIDs::tap2Level, "LEVEL", "Tap 2 Level", "Level of the second tap." },
        { ParamIDs::tap2Pan,   "PAN",   "Tap 2 Pan",   "Stereo position of the second tap." },
        { ParamIDs::tap3Time,  "TIME",  "Tap 3 Time",  "Delay of the third tap." },
        { ParamIDs::tap3Level, "LEVEL", "Tap 3 Level", "Level of the third tap." },
        { ParamIDs::tap3Pan,   "PAN",   "Tap 3 Pan",   "Stereo position of the third tap." },
        { ParamIDs::tap4Time,  "TIME",  "Tap 4 Time",  "Delay of the fourth tap." },
        { ParamIDs::tap4Level, "LEVEL", "Tap 4 Level", "Level of the fourth tap." },
        { ParamIDs::tap4Pan,   "PAN",   "Tap 4 Pan",   "Stereo position of the fourth tap." },
        { ParamIDs::feedback,  "FEEDBACK", "Feedback", "How much of the summed taps repeats." },
        { ParamIDs::lowCut,    "LOW CUT",  "Low Cut",  "High-pass in the feedback path." },
        { ParamIDs::highCut,   "HIGH CUT", "High Cut", "Low-pass in the feedback path; repeats get darker." },
        { ParamIDs::mix,       "MIX",      "Mix",      "Blend between dry input and the taps." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 16,
                   "the knob list and the attachments must stay the same length");

    constexpr const char* levelIDs[] = {
        ParamIDs::tap1Level, ParamIDs::tap2Level, ParamIDs::tap3Level, ParamIDs::tap4Level
    };
}

MyFirstMultiTapDelayAudioProcessorEditor::MyFirstMultiTapDelayAudioProcessorEditor (
        MyFirstMultiTapDelayAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (780, 600, 1280, 900);

    titleLabel.setText ("MyFirstMultiTapDelay", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    subtitleLabel.setText ("four taps with independent time, level and pan",
                           juce::dontSendNotification);
    subtitleLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    subtitleLabel.setColour (juce::Label::textColourId, textSecondary);
    subtitleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (subtitleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.5f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    for (size_t tap = 0; tap < tapLabels.size(); ++tap)
    {
        auto& label = tapLabels[tap];
        label.setText ("TAP " + juce::String ((int) tap + 1), juce::dontSendNotification);
        label.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
        label.setColour (juce::Label::textColourId, accent);
        label.setJustificationType (juce::Justification::centred);
        addAndMakeVisible (label);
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
    setSize (940, 680);
    startTimerHz (10);
}

MyFirstMultiTapDelayAudioProcessorEditor::~MyFirstMultiTapDelayAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstMultiTapDelayAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto area = getLocalBounds().reduced (16);
    area.removeFromTop (headerHeight);
    area.removeFromTop (tapHeaderHeight);

    const auto tapArea = area.removeFromTop ((int) ((float) area.getHeight() * 0.70f));

    g.setColour (panel);
    g.fillRoundedRectangle (tapArea.toFloat().expanded (4.0f), 8.0f);
    g.fillRoundedRectangle (area.toFloat().expanded (4.0f), 8.0f);

    g.setColour (accentDim.withAlpha (0.5f));

    for (int tap = 1; tap < 4; ++tap)
    {
        const auto x = (float) tapArea.getX()
                       + (float) tapArea.getWidth() * (float) tap / 4.0f;
        g.drawVerticalLine ((int) x, (float) tapArea.getY() + 10.0f,
                            (float) tapArea.getBottom() - 10.0f);
    }

    g.setColour (accentDim);
    g.drawHorizontalLine (area.getY() - 12, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstMultiTapDelayAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (headerHeight);
    titleLabel.setBounds (header.removeFromTop (30));
    subtitleLabel.setBounds (header);

    auto footer = area.removeFromBottom (footerHeight);
    infoLabel.setBounds (footer.removeFromTop (22));
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    auto tapHeader = area.removeFromTop (tapHeaderHeight);
    const auto columnWidth = tapHeader.getWidth() / (int) numTaps;

    for (size_t tap = 0; tap < tapLabels.size(); ++tap)
        tapLabels[tap].setBounds (tapHeader.getX() + (int) tap * columnWidth,
                                  tapHeader.getY(), columnWidth, tapHeader.getHeight());

    auto tapArea = area.removeFromTop ((int) ((float) area.getHeight() * 0.70f));

    const auto cellWidth  = tapArea.getWidth() / (int) numTaps;
    const auto cellHeight = tapArea.getHeight() / 3;

    for (size_t tap = 0; tap < numTaps; ++tap)
    {
        for (size_t row = 0; row < 3; ++row)
        {
            auto cell = juce::Rectangle<int> (tapArea.getX() + (int) tap * cellWidth,
                                              tapArea.getY() + (int) row * cellHeight,
                                              cellWidth, cellHeight).reduced (6);

            auto& knob = knobs[tap * 3 + row];
            knob.label.setBounds (cell.removeFromTop (16));
            knob.slider.setBounds (cell);
        }
    }

    const auto globalWidth = area.getWidth() / 4;

    for (size_t index = 0; index < 4; ++index)
    {
        auto cell = juce::Rectangle<int> (area.getX() + (int) index * globalWidth,
                                          area.getY(), globalWidth, area.getHeight()).reduced (8);

        auto& knob = knobs[numTaps * 3 + index];
        knob.label.setBounds (cell.removeFromTop (16));
        knob.slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstMultiTapDelayAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstMultiTapDelayAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    if (sampleRate <= 0.0)
    {
        infoLabel.setText ("not prepared", juce::dontSendNotification);
        return;
    }

    auto activeTaps = 0;

    for (auto* id : levelIDs)
        if (apvts.getRawParameterValue (id)->load() > 0.0f)
            ++activeTaps;

    infoLabel.setText (juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                           + juce::String (processorRef.getCurrentBlockSize()) + " samples  |  "
                           + juce::String (activeTaps) + " of 4 taps active",
                       juce::dontSendNotification);
}
