#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
    const juce::Colour backgroundTop    { 0xff1b2432 };
    const juce::Colour backgroundBottom { 0xff0c1119 };
    const juce::Colour accent           { 0xff7fd1c1 };
    const juce::Colour accentDim        { 0xff356b63 };
    const juce::Colour textPrimary      { 0xffe8eefc };
    const juce::Colour textSecondary    { 0xff8b9ab4 };

    constexpr int headerHeight = 56;
    constexpr int cloudHeight  = 76;
    constexpr int footerHeight = 64;

    constexpr int knobColumns = 4;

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
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 84, 18);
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
        { ParamIDs::position, "POSITION", "Position",  "How far behind the input each grain is read." },
        { ParamIDs::size,     "SIZE",     "Grain Size", "Length of one grain; short grains sound grainy, long ones smooth." },
        { ParamIDs::density,  "DENSITY",  "Density",   "Grains triggered per second." },
        { ParamIDs::spray,    "SPRAY",    "Spray",     "Random scatter of each grain's read position." },
        { ParamIDs::pitch,    "PITCH",    "Pitch",     "Playback speed of the grains in semitones." },
        { ParamIDs::spread,   "SPREAD",   "Spread",    "Extra delay on the right channel; widens the cloud." },
        { ParamIDs::feedback, "FEEDBACK", "Feedback",  "How much of the cloud is written back into the buffer." },
        { ParamIDs::mix,      "MIX",      "Mix",       "Blend between dry input and the granular cloud." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 8,
                   "the knob list and the attachments must stay the same length");

    // Deterministic pseudo-random in 0..1 for the display only; using the
    // audio-thread generator here would make the picture depend on play state.
    float hashToUnit (float value)
    {
        const auto hashed = std::sin (value) * 43758.5453f;
        return hashed - std::floor (hashed);
    }

    juce::Rectangle<int> contentArea (juce::Rectangle<int> bounds)
    {
        return bounds.reduced (16);
    }

    juce::Rectangle<int> cloudArea (juce::Rectangle<int> bounds)
    {
        auto area = contentArea (bounds);
        area.removeFromTop (headerHeight);
        return area.removeFromTop (cloudHeight).reduced (4, 0);
    }
}

MyFirstGranularDelayAudioProcessorEditor::MyFirstGranularDelayAudioProcessorEditor (
        MyFirstGranularDelayAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (620, 430, 1200, 760);

    titleLabel.setText ("MyFirstGranularDelay", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    subtitleLabel.setText ("granular delay with pitch, spray and stereo spread", juce::dontSendNotification);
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

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);

    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (760, 470);
    startTimerHz (10);
}

MyFirstGranularDelayAudioProcessorEditor::~MyFirstGranularDelayAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstGranularDelayAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    const auto cloud = cloudArea (getLocalBounds());

    g.setColour (accentDim.withAlpha (0.5f));
    g.fillRoundedRectangle (cloud.toFloat(), 6.0f);

    const auto density  = apvts.getRawParameterValue (ParamIDs::density)->load();
    const auto spray    = apvts.getRawParameterValue (ParamIDs::spray)->load() / 200.0f;
    const auto size     = apvts.getRawParameterValue (ParamIDs::size)->load() / 500.0f;
    const auto spread   = apvts.getRawParameterValue (ParamIDs::spread)->load() / 50.0f;
    const auto feedback = juce::jlimit (0.0f, 0.9f,
                                        apvts.getRawParameterValue (ParamIDs::feedback)->load() * 0.01f);

    // One dot per grain: the count follows DENSITY, the jitter follows SPRAY,
    // the radius follows SIZE and the left/right skew follows SPREAD. Nothing
    // here reads audio state, so the picture is stable while the plugin runs.
    const auto count = juce::jlimit (1, 40, (int) std::round (density));

    for (int index = 0; index < count; ++index)
    {
        const auto across = hashToUnit ((float) index * 12.9898f);
        const auto down   = hashToUnit ((float) index * 78.233f + 1.7f);

        const auto centre = (float) (index + 1) / (float) (count + 1);
        const auto x = (float) cloud.getX()
                           + (float) cloud.getWidth()
                                 * juce::jlimit (0.02f, 0.98f,
                                                 centre + (across - 0.5f) * spray * 0.8f
                                                     + spread * 0.05f * (down - 0.5f));
        const auto y = (float) cloud.getCentreY()
                           + (down - 0.5f) * (float) cloud.getHeight() * 0.72f;
        const auto radius = 2.0f + 5.5f * size;

        g.setColour (accent.withAlpha (juce::jlimit (0.2f, 0.85f, 0.3f + 0.6f * feedback)));
        g.fillEllipse (x - radius, y - radius, radius * 2.0f, radius * 2.0f);
    }

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - footerHeight - 14, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstGranularDelayAudioProcessorEditor::resized()
{
    auto area = contentArea (getLocalBounds());

    auto header = area.removeFromTop (headerHeight);
    titleLabel.setBounds (header.removeFromTop (30));
    subtitleLabel.setBounds (header);

    area.removeFromTop (cloudHeight);

    auto footer = area.removeFromBottom (footerHeight);
    infoLabel.setBounds (footer.removeFromTop (22));
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    const auto rows = (int) knobs.size() / knobColumns;
    const auto cellWidth = area.getWidth() / knobColumns;
    const auto cellHeight = area.getHeight() / rows;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto column = (int) index % knobColumns;
        const auto row = (int) index / knobColumns;

        auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                          area.getY() + row * cellHeight,
                                          cellWidth, cellHeight).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstGranularDelayAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstGranularDelayAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    if (sampleRate <= 0.0)
    {
        infoLabel.setText ("not prepared", juce::dontSendNotification);
        return;
    }

    const auto positionMs = apvts.getRawParameterValue (ParamIDs::position)->load();
    const auto sizeMs = apvts.getRawParameterValue (ParamIDs::size)->load();
    const auto density = apvts.getRawParameterValue (ParamIDs::density)->load();

    const auto overlap = juce::jmax (1.0f, density * sizeMs * 0.001f);

    infoLabel.setText (juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                           + juce::String (processorRef.getCurrentBlockSize()) + " samples  |  tap "
                           + juce::String (positionMs, 1) + " ms  |  "
                           + juce::String (overlap, 1) + "x overlap",
                       juce::dontSendNotification);
}
