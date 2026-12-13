#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff101820 };
    const juce::Colour backgroundBottom { 0xff05080b };
    const juce::Colour panel            { 0xff0a1118 };
    const juce::Colour grid             { 0xff24313c };
    const juce::Colour gridStrong       { 0xff3a4a58 };
    const juce::Colour accent           { 0xff54d1e8 };
    const juce::Colour accentRight      { 0xffe8a854 };
    const juce::Colour textPrimary      { 0xffe6eef5 };
    const juce::Colour textSecondary    { 0xff8899a8 };

    constexpr int headerHeight   = 52;
    constexpr int controlsHeight = 112;
}

MyFirstOscilloscopeAudioProcessorEditor::MyFirstOscilloscopeAudioProcessorEditor (
        MyFirstOscilloscopeAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (520, 320, 1200, 760);

    titleLabel.setText ("MyFirstOscilloscope", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    hintLabel.setFont (juce::Font (juce::FontOptions (11.0f)));
    hintLabel.setColour (juce::Label::textColourId, textSecondary);
    hintLabel.setJustificationType (juce::Justification::centredLeft);
    hintLabel.setText ("Rising-edge trigger on the left channel", juce::dontSendNotification);
    addAndMakeVisible (hintLabel);

    timebaseLabel.setText ("TIMEBASE", juce::dontSendNotification);
    triggerLabel.setText ("TRIGGER", juce::dontSendNotification);
    channelLabel.setText ("CHANNEL", juce::dontSendNotification);

    for (auto* label : { &timebaseLabel, &triggerLabel, &channelLabel })
    {
        label->setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        label->setColour (juce::Label::textColourId, textSecondary);
        label->setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (label);
    }

    const auto configureSlider = [this] (juce::Slider& slider, const juce::String& title,
                                         const juce::String& description)
    {
        slider.setSliderStyle (juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 86, 20);
        slider.setColour (juce::Slider::trackColourId, accent);
        slider.setColour (juce::Slider::thumbColourId, textPrimary);
        slider.setColour (juce::Slider::textBoxTextColourId, textPrimary);
        slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        slider.setTitle (title);
        slider.setDescription (description);
        slider.setTooltip (description);
        addAndMakeVisible (slider);
    };

    configureSlider (timebaseSlider, "Timebase",
                     "Visible time window, from 1 ms to 100 ms.");
    configureSlider (triggerSlider, "Trigger",
                     "Level where a rising edge starts the trace.");

    channelBox.addItemList ({ "Stereo", "Left", "Right", "Mid" }, 1);
    channelBox.setTitle ("Channel");
    channelBox.setDescription ("Which signal is drawn in the scope.");
    channelBox.setTooltip ("Which signal is drawn in the scope.");
    addAndMakeVisible (channelBox);

    timebaseAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        apvts, ParamIDs::timebase, timebaseSlider);
    triggerAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        apvts, ParamIDs::trigger, triggerSlider);
    channelAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        apvts, ParamIDs::channel, channelBox);

    updateStatus();
    setSize (680, 420);
    startTimerHz (30);
}

MyFirstOscilloscopeAudioProcessorEditor::~MyFirstOscilloscopeAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
juce::Rectangle<int> MyFirstOscilloscopeAudioProcessorEditor::getScopeArea() const
{
    auto area = getLocalBounds().reduced (16);
    area.removeFromTop (headerHeight);
    area.removeFromBottom (controlsHeight);
    return area.reduced (0, 6);
}

void MyFirstOscilloscopeAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    const auto scopeArea = getScopeArea();
    drawGrid (g, scopeArea);

    const auto& scope = processorRef.getScope();
    const auto frames = scope.getDisplayFrames();

    if (frames < 2)
    {
        drawIdle (g, scopeArea);
        return;
    }

    const auto mode = (int) apvts.getRawParameterValue (ParamIDs::channel)->load();

    switch (mode)
    {
        case (int) MyFirstOscilloscopeAudioProcessor::ChannelMode::left:
            drawTrace (g, scopeArea, scope.getChannelData (0), frames, accent);
            break;

        case (int) MyFirstOscilloscopeAudioProcessor::ChannelMode::right:
            drawTrace (g, scopeArea, scope.getChannelData (1), frames, accentRight);
            break;

        case (int) MyFirstOscilloscopeAudioProcessor::ChannelMode::mid:
            drawTrace (g, scopeArea, midBuffer.data(), frames, accent);
            break;

        case (int) MyFirstOscilloscopeAudioProcessor::ChannelMode::stereo:
        default:
            drawTrace (g, scopeArea, scope.getChannelData (1), frames,
                       accentRight.withAlpha (0.75f));
            drawTrace (g, scopeArea, scope.getChannelData (0), frames, accent);
            break;
    }
}

void MyFirstOscilloscopeAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (headerHeight);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto controls = area.removeFromBottom (controlsHeight);

    auto timebaseRow = controls.removeFromTop (28);
    timebaseLabel.setBounds (timebaseRow.removeFromLeft (78));
    timebaseSlider.setBounds (timebaseRow);
    controls.removeFromTop (4);

    auto triggerRow = controls.removeFromTop (28);
    triggerLabel.setBounds (triggerRow.removeFromLeft (78));
    triggerSlider.setBounds (triggerRow);
    controls.removeFromTop (4);

    auto channelRow = controls.removeFromTop (28);
    channelLabel.setBounds (channelRow.removeFromLeft (78));
    channelBox.setBounds (channelRow.removeFromLeft (160));
    hintLabel.setBounds (controls.removeFromTop (18));
}

//==============================================================================
void MyFirstOscilloscopeAudioProcessorEditor::timerCallback()
{
    processorRef.updateDisplay();

    const auto& scope = processorRef.getScope();
    const auto frames = scope.getDisplayFrames();

    if (frames > 0)
    {
        const auto* left  = scope.getChannelData (0);
        const auto* right = scope.getChannelData (1);

        for (int i = 0; i < frames; ++i)
            midBuffer[(size_t) i] = 0.5f * (left[i] + right[i]);
    }

    updateStatus();
    repaint();
}

void MyFirstOscilloscopeAudioProcessorEditor::updateStatus()
{
    const auto sampleRate = processorRef.getSampleRate();
    const auto frames = processorRef.getScope().getDisplayFrames();

    if (sampleRate <= 0.0)
    {
        statusLabel.setText ("not prepared", juce::dontSendNotification);
        return;
    }

    const auto milliseconds = (double) apvts.getRawParameterValue (ParamIDs::timebase)->load();

    statusLabel.setText (juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                             + juce::String (milliseconds, 1) + " ms  |  "
                             + juce::String (frames) + " frames",
                         juce::dontSendNotification);
}

//==============================================================================
void MyFirstOscilloscopeAudioProcessorEditor::drawGrid (juce::Graphics& g,
                                                        juce::Rectangle<int> area) const
{
    g.setColour (panel);
    g.fillRoundedRectangle (area.toFloat(), 4.0f);

    const auto bounds = area.toFloat().reduced (1.0f);

    g.setColour (grid);

    for (int division = 1; division < 8; ++division)
    {
        const auto x = bounds.getX() + bounds.getWidth() * (float) division / 8.0f;
        g.drawVerticalLine ((int) x, bounds.getY(), bounds.getBottom());
    }

    const auto centreY = bounds.getCentreY();
    const auto quarter = bounds.getHeight() * 0.25f;

    g.setColour (gridStrong);
    g.drawHorizontalLine ((int) centreY, bounds.getX(), bounds.getRight());
    g.setColour (grid);
    g.drawHorizontalLine ((int) (centreY - quarter), bounds.getX(), bounds.getRight());
    g.drawHorizontalLine ((int) (centreY + quarter), bounds.getX(), bounds.getRight());

    g.setColour (textSecondary.withAlpha (0.6f));
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("+1", area.reduced (6, 2), juce::Justification::topLeft);
    g.drawText ("0", area.reduced (6, 0), juce::Justification::centredLeft);
    g.drawText ("-1", area.reduced (6, 2), juce::Justification::bottomLeft);
}

void MyFirstOscilloscopeAudioProcessorEditor::drawIdle (juce::Graphics& g,
                                                        juce::Rectangle<int> area) const
{
    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (13.0f)));
    g.drawText ("waiting for audio...", area, juce::Justification::centred);
}

void MyFirstOscilloscopeAudioProcessorEditor::drawTrace (juce::Graphics& g,
                                                         juce::Rectangle<int> area,
                                                         const float* data,
                                                         int numFrames,
                                                         juce::Colour colour) const
{
    if (data == nullptr || numFrames < 2 || area.getWidth() < 2 || area.getHeight() < 2)
        return;

    const auto centreY = (float) area.getCentreY();
    const auto halfHeight = (float) area.getHeight() * 0.5f - 4.0f;

    const auto toY = [centreY, halfHeight] (float value)
    {
        return centreY - juce::jlimit (-1.0f, 1.0f, value) * halfHeight;
    };

    if (numFrames <= area.getWidth() * 2)
    {
        juce::Path path;

        for (int i = 0; i < numFrames; ++i)
        {
            const auto x = (float) area.getX()
                           + (float) i / (float) (numFrames - 1) * (float) area.getWidth();
            const auto y = toY (data[i]);

            if (i == 0)
                path.startNewSubPath (x, y);
            else
                path.lineTo (x, y);
        }

        g.setColour (colour);
        g.strokePath (path, juce::PathStrokeType (1.5f));
        return;
    }

    // More samples than pixels: draw the min/max column envelope, which is what
    // makes dense material look like a waveform rather than a smear.
    juce::Path bars;

    for (int x = 0; x < area.getWidth(); ++x)
    {
        const auto first = (int) ((int64_t) x * numFrames / area.getWidth());
        auto last = (int) ((int64_t) (x + 1) * numFrames / area.getWidth());
        last = juce::jlimit (first + 1, numFrames, last);

        float minimum = data[first];
        float maximum = data[first];

        for (int i = first + 1; i < last; ++i)
        {
            minimum = juce::jmin (minimum, data[i]);
            maximum = juce::jmax (maximum, data[i]);
        }

        const auto px = (float) (area.getX() + x) + 0.5f;
        bars.startNewSubPath (px, toY (maximum));
        bars.lineTo (px, toY (minimum));
    }

    g.setColour (colour.withAlpha (0.85f));
    g.strokePath (bars, juce::PathStrokeType (1.0f));
}
