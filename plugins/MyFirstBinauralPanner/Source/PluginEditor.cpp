#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1d2b33 };
    const juce::Colour backgroundBottom { 0xff0d1216 };
    const juce::Colour accent           { 0xff4fc3d9 };
    const juce::Colour accentDim        { 0xff1f5a66 };
    const juce::Colour textPrimary      { 0xffeef6f8 };
    const juce::Colour textSecondary    { 0xff8fa6ad };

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
        { ParamIDs::azimuth,  "AZIMUTH",  "Azimuth",  "Position around the head: left, centre or right." },
        { ParamIDs::distance, "DISTANCE", "Distance", "Distance from the listener; adds delay and air loss." },
        { ParamIDs::air,      "AIR",      "Air",      "How strongly the far ear loses high frequencies." },
        { ParamIDs::output,   "OUTPUT",   "Output",   "Output trim." },
        { ParamIDs::mix,      "MIX",      "Mix",      "Blend between the original signal and the panned one." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 5,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> headArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).removeFromTop (150).reduced (8);
    }
}

MyFirstBinauralPannerAudioProcessorEditor::MyFirstBinauralPannerAudioProcessorEditor (
        MyFirstBinauralPannerAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (640, 420, 1100, 760);

    titleLabel.setText ("MyFirstBinauralPanner", juce::dontSendNotification);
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

        knob.slider.onValueChange = [this] { repaint (headArea (getLocalBounds())); };
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (640, 420);
    startTimerHz (10);
}

MyFirstBinauralPannerAudioProcessorEditor::~MyFirstBinauralPannerAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstBinauralPannerAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto head = headArea (getLocalBounds());
    g.setColour (textSecondary.withAlpha (0.2f));
    g.drawRoundedRectangle (head.toFloat(), 4.0f, 1.0f);

    drawHead (g, head.reduced (10));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstBinauralPannerAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (36);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    area.removeFromTop (150 + 8);

    // Five knobs in one row.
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
void MyFirstBinauralPannerAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstBinauralPannerAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}

void MyFirstBinauralPannerAudioProcessorEditor::drawHead (juce::Graphics& g,
                                                          juce::Rectangle<int> area) const
{
    const auto azimuth = knobs[0].slider.getValue();
    const auto distance = knobs[1].slider.getValue();

    const auto centre = area.getCentre().toFloat();
    const auto radius = juce::jmin ((float) area.getWidth() * 0.18f,
                                    (float) area.getHeight() * 0.4f);

    g.setColour (textSecondary.withAlpha (0.35f));
    g.drawLine (centre.x - radius * 1.8f, centre.y,
                centre.x + radius * 1.8f, centre.y, 1.0f);

    g.setColour (accentDim);
    g.fillEllipse (juce::Rectangle<float> (radius * 1.5f, radius * 1.5f).withCentre (centre));

    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    g.drawText ("L", juce::Rectangle<float> (centre.x - radius * 2.2f, centre.y - 8.0f, 16.0f, 16.0f),
                juce::Justification::centred);
    g.drawText ("R", juce::Rectangle<float> (centre.x + radius * 1.9f, centre.y - 8.0f, 16.0f, 16.0f),
                juce::Justification::centred);

    // The source sits in front of the head, moving sideways with the azimuth.
    const auto angle = juce::degreesToRadians (azimuth);
    const auto reach = radius * 2.6f;
    const auto source = juce::Point<float> (centre.x + std::sin (angle) * reach,
                                            centre.y - radius * 1.9f);

    g.setColour (accent.withAlpha (0.35f));
    g.drawLine (centre.x, centre.y, source.x, source.y, 1.0f);

    g.setColour (accent);
    g.fillEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre (source));

    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText (juce::String (azimuth, 1) + " deg  /  " + juce::String (distance, 2) + " m",
                area.removeFromBottom (14), juce::Justification::centred);
}
