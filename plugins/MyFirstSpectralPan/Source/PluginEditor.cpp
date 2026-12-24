#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1d2a2b };
    const juce::Colour backgroundBottom { 0xff0c1112 };
    const juce::Colour accent           { 0xff3ec7b0 };
    const juce::Colour accentDim        { 0xff1f6b60 };
    const juce::Colour textPrimary      { 0xffeaf6f3 };
    const juce::Colour textSecondary    { 0xff8fa8a3 };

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
        { ParamIDs::lowCrossover,  "LOW XOVER",  "Low crossover",  "Top of the low band." },
        { ParamIDs::highCrossover, "HIGH XOVER", "High crossover", "Bottom of the high band." },
        { ParamIDs::output,        "OUTPUT",     "Output",         "Output trim." },
        { ParamIDs::lowPan,        "LOW PAN",    "Low pan",        "Stereo position of the low band." },
        { ParamIDs::midPan,        "MID PAN",    "Mid pan",        "Stereo position of the mid band." },
        { ParamIDs::highPan,       "HIGH PAN",   "High pan",       "Stereo position of the high band." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 6,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> fieldArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).removeFromTop (124).reduced (8);
    }

    constexpr const char* bandNames[] = { "LOW", "MID", "HIGH" };
}

MyFirstSpectralPanAudioProcessorEditor::MyFirstSpectralPanAudioProcessorEditor (
        MyFirstSpectralPanAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (600, 420, 1100, 760);

    titleLabel.setText ("MyFirstSpectralPan", juce::dontSendNotification);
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

        knob.slider.onValueChange = [this] { repaint (fieldArea (getLocalBounds())); };
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (620, 460);
    startTimerHz (10);
}

MyFirstSpectralPanAudioProcessorEditor::~MyFirstSpectralPanAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstSpectralPanAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto field = fieldArea (getLocalBounds());
    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawRoundedRectangle (field.toFloat(), 4.0f, 1.0f);

    drawBandField (g, field.reduced (10, 8));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstSpectralPanAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (36);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    area.removeFromTop (124 + 8);

    const auto cellWidth = area.getWidth() / 3;
    const auto cellHeight = area.getHeight() / 2;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = juce::Rectangle<int> (area.getX() + (int) (index % 3) * cellWidth,
                                          area.getY() + (int) (index / 3) * cellHeight,
                                          cellWidth, cellHeight).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstSpectralPanAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstSpectralPanAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}

void MyFirstSpectralPanAudioProcessorEditor::drawBandField (juce::Graphics& g,
                                                            juce::Rectangle<int> area) const
{
    const auto laneHeight = area.getHeight() / 3;

    // Knobs 3, 4, 5 are the three band pans, in low / mid / high order.
    for (size_t band = 0; band < 3; ++band)
    {
        auto lane = juce::Rectangle<int> (area.getX(), area.getY() + (int) band * laneHeight,
                                          area.getWidth(), laneHeight).reduced (2);

        const auto pan = (float) knobs[3 + band].slider.getValue();
        const auto centreX = (float) lane.getCentreX();
        const auto travel = (float) lane.getWidth() * 0.42f;
        const auto dotX = centreX + pan * travel;

        g.setColour (textSecondary.withAlpha (0.35f));
        g.drawHorizontalLine (lane.getCentreY(), (float) lane.getX(), (float) lane.getRight());
        g.drawVerticalLine ((int) centreX, (float) lane.getY() + 4.0f,
                            (float) lane.getBottom() - 4.0f);

        g.setColour (textSecondary);
        g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
        g.drawText (bandNames[band], lane.removeFromLeft (40),
                    juce::Justification::centredLeft);

        g.setColour (accent);
        g.fillEllipse (dotX - 5.0f, (float) lane.getCentreY() - 5.0f, 10.0f, 10.0f);
    }
}
