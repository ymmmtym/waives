#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff262430 };
    const juce::Colour backgroundBottom { 0xff101016 };
    const juce::Colour accent           { 0xffc9a227 };
    const juce::Colour accentDim        { 0xff5c4a1a };
    const juce::Colour textPrimary      { 0xfff3f0e8 };
    const juce::Colour textSecondary    { 0xff9a958a };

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
        const char* invertParameterID;
        const char* label;
        const char* title;
        const char* description;
    };

    // Column-major order: left input row first, then the right input row.
    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::leftToLeft,   ParamIDs::invertLeftToLeft,   "L > L", "Left to Left",   "Gain from the left input to the left output." },
        { ParamIDs::leftToRight,  ParamIDs::invertLeftToRight,  "L > R", "Left to Right",  "Gain from the left input to the right output." },
        { ParamIDs::rightToLeft,  ParamIDs::invertRightToLeft,  "R > L", "Right to Left",  "Gain from the right input to the left output." },
        { ParamIDs::rightToRight, ParamIDs::invertRightToRight, "R > R", "Right to Right", "Gain from the right input to the right output." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 4,
                   "the knob list and the attachments must stay the same length");
}

MyFirstStereoMatrixAudioProcessorEditor::MyFirstStereoMatrixAudioProcessorEditor (
        MyFirstStereoMatrixAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (460, 380, 900, 700);

    titleLabel.setText ("MyFirstStereoMatrix", juce::dontSendNotification);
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

        // Double click returns the knob to the parameter's own default, so the
        // shortcut and the session state can never disagree.
        if (auto* parameter = apvts.getParameter (spec.parameterID))
            knob.slider.setDoubleClickReturnValue (
                true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

        addAndMakeVisible (knob.label);
        addAndMakeVisible (knob.slider);

        attachments[index] = std::make_unique<SliderAttachment> (apvts, spec.parameterID,
                                                                 knob.slider);

        auto& invert = invertButtons[index];
        invert.setButtonText (juce::String::charToString ((juce::juce_wchar) 0x00b1));
        invert.setTooltip ("Invert the polarity of this matrix cell.");
        invert.setColour (juce::ToggleButton::textColourId, textPrimary);
        invert.setColour (juce::ToggleButton::tickColourId, accent);
        addAndMakeVisible (invert);

        invertAttachments[index] = std::make_unique<ButtonAttachment> (apvts,
                                                                      spec.invertParameterID,
                                                                      invert);
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (460, 380);
    startTimerHz (10);
}

MyFirstStereoMatrixAudioProcessorEditor::~MyFirstStereoMatrixAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstStereoMatrixAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    // The four gains drawn as the routing they describe: two inputs on the
    // left, two outputs on the right.
    auto area = getLocalBounds().reduced (16);
    area.removeFromTop (44);
    auto diagram = area.removeFromTop (54).reduced (8, 4);

    const auto leftX  = (float) diagram.getX() + 8.0f;
    const auto rightX = (float) diagram.getRight() - 8.0f;
    const auto topY   = (float) diagram.getY() + 10.0f;
    const auto bottomY = (float) diagram.getBottom() - 10.0f;

    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("L", juce::Rectangle<float> (leftX - 6.0f, topY - 16.0f, 12.0f, 12.0f),
                juce::Justification::centred);
    g.drawText ("R", juce::Rectangle<float> (leftX - 6.0f, bottomY + 4.0f, 12.0f, 12.0f),
                juce::Justification::centred);
    g.drawText ("L", juce::Rectangle<float> (rightX - 6.0f, topY - 16.0f, 12.0f, 12.0f),
                juce::Justification::centred);
    g.drawText ("R", juce::Rectangle<float> (rightX - 6.0f, bottomY + 4.0f, 12.0f, 12.0f),
                juce::Justification::centred);

    const auto gainFor = [this] (const char* id)
    {
        const auto* parameter = apvts.getParameter (id);
        return parameter != nullptr ? parameter->convertFrom0to1 (parameter->getValue()) : -60.0f;
    };

    const auto drawPath = [&g] (juce::Point<float> from, juce::Point<float> to, float gainDb)
    {
        // -60 dB reads as "off", so the path disappears instead of drawing a
        // hairline that suggests a connection.
        const auto level = juce::jlimit (0.0f, 1.0f, (gainDb + 60.0f) / 66.0f);
        g.setColour (accent.withAlpha (0.15f + 0.85f * level));
        g.drawLine (juce::Line<float> (from, to), 1.0f + 1.5f * level);
    };

    drawPath ({ leftX, topY }, { rightX, topY }, gainFor (ParamIDs::leftToLeft));
    drawPath ({ leftX, topY }, { rightX, bottomY }, gainFor (ParamIDs::leftToRight));
    drawPath ({ leftX, bottomY }, { rightX, topY }, gainFor (ParamIDs::rightToLeft));
    drawPath ({ leftX, bottomY }, { rightX, bottomY }, gainFor (ParamIDs::rightToRight));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstStereoMatrixAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (36);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    area.removeFromTop (54 + 8);

    // Two rows of two knobs, matching the matrix layout in the diagram.
    const auto rowHeight = area.getHeight() / 2;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto column = (int) (index % 2);
        const auto row    = (int) (index / 2);

        auto cell = juce::Rectangle<int> (area.getX() + column * area.getWidth() / 2,
                                          area.getY() + row * rowHeight,
                                          area.getWidth() / 2, rowHeight).reduced (8);

        auto labelRow = cell.removeFromTop (16);
        invertButtons[index].setBounds (labelRow.removeFromRight (22));
        knobs[index].label.setBounds (labelRow);
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstStereoMatrixAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstStereoMatrixAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}
