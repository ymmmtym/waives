#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1b2432 };
    const juce::Colour backgroundBottom { 0xff0c1119 };
    const juce::Colour accent           { 0xff6f9cff };
    const juce::Colour accentDim        { 0xff3a5686 };
    const juce::Colour textPrimary      { 0xffe8eefc };
    const juce::Colour textSecondary    { 0xff8b9ab4 };

    constexpr int headerHeight = 56;
    constexpr int echoHeight   = 48;
    constexpr int footerHeight = 64;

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
        { ParamIDs::time,     "TIME",      "Time",     "Delay between the echoes." },
        { ParamIDs::feedback, "FEEDBACK",  "Feedback", "How much of each echo is fed back into the line." },
        { ParamIDs::lowCut,   "LOW CUT",   "Low Cut",  "High-pass in the feedback path; keeps the repeats from muddying." },
        { ParamIDs::highCut,  "HIGH CUT",  "High Cut", "Low-pass in the feedback path; each repeat gets darker." },
        { ParamIDs::mix,      "MIX",       "Mix",      "Blend between dry input and delayed signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 5,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> contentArea (juce::Rectangle<int> bounds)
    {
        return bounds.reduced (16);
    }

    juce::Rectangle<int> echoStripArea (juce::Rectangle<int> bounds)
    {
        auto area = contentArea (bounds);
        area.removeFromTop (headerHeight);
        return area.removeFromTop (echoHeight).reduced (4, 0);
    }
}

MyFirstStereoDelayAudioProcessorEditor::MyFirstStereoDelayAudioProcessorEditor (
        MyFirstStereoDelayAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (640, 400, 1100, 720);

    titleLabel.setText ("MyFirstStereoDelay", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    subtitleLabel.setText ("ping-pong delay with filtered feedback", juce::dontSendNotification);
    subtitleLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    subtitleLabel.setColour (juce::Label::textColourId, textSecondary);
    subtitleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (subtitleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.5f));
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

    for (auto* button : { &pingPongButton, &bypassButton })
    {
        button->setColour (juce::ToggleButton::textColourId, textPrimary);
        button->setColour (juce::ToggleButton::tickColourId, accent);
        addAndMakeVisible (*button);
    }

    pingPongAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::pingPong, pingPongButton);
    bypassAttachment   = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (640, 400);
    startTimerHz (10);
}

MyFirstStereoDelayAudioProcessorEditor::~MyFirstStereoDelayAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstStereoDelayAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    const auto echo = echoStripArea (getLocalBounds());

    // One dot per echo, alternating height while ping-pong is on. The dot fades
    // with the feedback amount, so the display tracks the knob without state.
    const auto timeMs   = apvts.getRawParameterValue (ParamIDs::time)->load();
    const auto feedback = juce::jlimit (0.0f, 0.95f,
                                        apvts.getRawParameterValue (ParamIDs::feedback)->load() * 0.01f);
    const auto pingPong = apvts.getRawParameterValue (ParamIDs::pingPong)->load() > 0.5f;

    const auto centreY = (float) echo.getCentreY();

    g.setColour (accentDim.withAlpha (0.6f));
    g.fillRoundedRectangle (echo.toFloat().withSizeKeepingCentre ((float) echo.getWidth() - 24.0f, 2.0f),
                            1.0f);

    const auto spacing = juce::jlimit (16.0f, (float) echo.getWidth() / 3.0f,
                                       (float) echo.getWidth() * (timeMs / 2000.0f));

    auto amplitude = 1.0f;

    for (int tap = 1; tap <= 8; ++tap)
    {
        const auto x = 12.0f + spacing * (float) tap;

        if (x > (float) echo.getWidth() - 8.0f)
            break;

        const auto y = pingPong && tap % 2 == 0 ? centreY + 9.0f : centreY - 9.0f;
        const auto radius = 2.0f + 4.0f * amplitude;

        g.setColour (accent.withAlpha (juce::jlimit (0.12f, 0.9f, amplitude)));
        g.fillEllipse (x - radius, y - radius, radius * 2.0f, radius * 2.0f);

        amplitude *= feedback;

        if (amplitude < 0.05f)
            break;
    }

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - footerHeight - 14, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstStereoDelayAudioProcessorEditor::resized()
{
    auto area = contentArea (getLocalBounds());

    auto header = area.removeFromTop (headerHeight);
    titleLabel.setBounds (header.removeFromTop (30));
    subtitleLabel.setBounds (header);

    area.removeFromTop (echoHeight);

    auto footer = area.removeFromBottom (footerHeight);
    infoLabel.setBounds (footer.removeFromTop (22));

    pingPongButton.setBounds (footer.removeFromLeft (130).withSizeKeepingCentre (120, 24));
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    const auto cellWidth = area.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = juce::Rectangle<int> (area.getX() + (int) index * cellWidth,
                                          area.getY(), cellWidth, area.getHeight()).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstStereoDelayAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();

    // The echo display is derived from TIME / FEEDBACK / PING-PONG, so it needs
    // a repaint while those knobs move.
    repaint (echoStripArea (getLocalBounds()));
}

void MyFirstStereoDelayAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto timeMs = apvts.getRawParameterValue (ParamIDs::time)->load();

    if (sampleRate <= 0.0)
    {
        infoLabel.setText ("not prepared", juce::dontSendNotification);
        return;
    }

    const auto samples = timeMs * 0.001 * sampleRate;

    infoLabel.setText (juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                           + juce::String (processorRef.getCurrentBlockSize()) + " samples  |  tap "
                           + juce::String (timeMs, 1) + " ms ("
                           + juce::String (juce::roundToInt (samples)) + " smp)",
                       juce::dontSendNotification);
}
