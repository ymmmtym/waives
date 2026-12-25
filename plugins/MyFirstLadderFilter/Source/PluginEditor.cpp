#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
    const juce::Colour backgroundTop    { 0xff232a26 };
    const juce::Colour backgroundBottom { 0xff0e1210 };
    const juce::Colour accent           { 0xff5fd08a };
    const juce::Colour accentDim        { 0xff2f5c3d };
    const juce::Colour textPrimary      { 0xffeef5ef };
    const juce::Colour textSecondary    { 0xff8f9c93 };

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
        { ParamIDs::cutoff,    "CUTOFF",    "Cutoff",    "Corner frequency of the ladder low-pass." },
        { ParamIDs::resonance, "RESONANCE", "Resonance", "Feedback into the ladder; high values self-oscillate." },
        { ParamIDs::drive,     "DRIVE",     "Drive",     "Level pushed into the saturating input stage." },
        { ParamIDs::output,    "OUTPUT",    "Output",    "Output trim." },
        { ParamIDs::mix,       "MIX",       "Mix",       "Dry to filtered blend." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 5,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> responseArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).removeFromTop (150).reduced (8);
    }

    // Magnitude of the analog prototype 1 / ((1 + jr)^p + k), with the (1 + k)
    // passband compensation, in dB. Drawing only, so no realtime constraints.
    double responseDb (double ratio, int poles, double feedback, double outputDb)
    {
        const auto a = 1.0 - ratio * ratio;
        const auto b = 2.0 * ratio;

        double real = 0.0;
        double imag = 0.0;

        if (poles == 2)
        {
            real = a + feedback;
            imag = b;
        }
        else
        {
            real = a * a - b * b + feedback;
            imag = 2.0 * a * b;
        }

        const auto magnitude = (1.0 + feedback) / std::sqrt (real * real + imag * imag);
        return 20.0 * std::log10 (juce::jmax (1.0e-6, magnitude)) + outputDb;
    }
}

MyFirstLadderFilterAudioProcessorEditor::MyFirstLadderFilterAudioProcessorEditor (
        MyFirstLadderFilterAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (640, 420, 1100, 760);

    titleLabel.setText ("MyFirstLadderFilter", juce::dontSendNotification);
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

        knob.slider.onValueChange = [this] { repaint (responseArea (getLocalBounds())); };
    }

    styleKnobLabel (slopeLabel, "SLOPE");
    addAndMakeVisible (slopeLabel);

    slopeBox.addItem ("12 dB/oct", 1);
    slopeBox.addItem ("24 dB/oct", 2);
    slopeBox.setColour (juce::ComboBox::backgroundColourId, backgroundBottom);
    slopeBox.setColour (juce::ComboBox::textColourId, textPrimary);
    slopeBox.setColour (juce::ComboBox::outlineColourId, accentDim);
    slopeBox.setColour (juce::ComboBox::arrowColourId, accent);
    addAndMakeVisible (slopeBox);
    slopeAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::slope, slopeBox);
    slopeBox.onChange = [this] { repaint (responseArea (getLocalBounds())); };

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (640, 420);
    startTimerHz (10);
}

MyFirstLadderFilterAudioProcessorEditor::~MyFirstLadderFilterAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstLadderFilterAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto response = responseArea (getLocalBounds());
    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawRoundedRectangle (response.toFloat(), 4.0f, 1.0f);

    // 0 dB reference line.
    g.setColour (textSecondary.withAlpha (0.2f));
    g.drawHorizontalLine (response.getCentreY(), (float) response.getX(),
                          (float) response.getRight());

    drawResponse (g, response.reduced (8));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstLadderFilterAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (36);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));
    slopeLabel.setBounds (footer.removeFromRight (60).withSizeKeepingCentre (56, 18));
    slopeBox.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (104, 24));

    area.removeFromTop (150 + 8);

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
void MyFirstLadderFilterAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstLadderFilterAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}

void MyFirstLadderFilterAudioProcessorEditor::drawResponse (juce::Graphics& g,
                                                            juce::Rectangle<int> area) const
{
    const auto cutoff = (double) apvts.getRawParameterValue (ParamIDs::cutoff)->load();
    const auto resonance = (double) apvts.getRawParameterValue (ParamIDs::resonance)->load();
    const auto slopeIndex = apvts.getRawParameterValue (ParamIDs::slope)->load();
    const auto outputDb = (double) apvts.getRawParameterValue (ParamIDs::output)->load();

    const auto poles = slopeIndex > 0.5f ? 4 : 2;
    const auto feedback = juce::jlimit (0.0, 1.0, resonance / 100.0) * 4.0;

    const auto width = juce::jmax (1, area.getWidth());
    const auto scale = (double) area.getHeight() * 0.5 / 30.0;   // +-30 dB across the height
    const auto centreY = (double) area.getCentreY();

    juce::Path curve;

    for (int x = 0; x <= width; ++x)
    {
        // 20 Hz .. 20 kHz on a log axis.
        const auto fraction = (double) x / (double) width;
        const auto frequency = 20.0 * std::pow (1000.0, fraction);
        const auto ratio = frequency / juce::jmax (20.0, cutoff);
        const auto db = responseDb (ratio, poles, feedback, outputDb);

        const auto y = centreY - juce::jlimit (-30.0, 30.0, db) * scale;

        if (x == 0)
            curve.startNewSubPath ((float) (area.getX() + x), (float) y);
        else
            curve.lineTo ((float) (area.getX() + x), (float) y);
    }

    g.setColour (accent);
    g.strokePath (curve, juce::PathStrokeType (2.0f));

    auto labels = area.removeFromBottom (14);
    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("20 Hz", labels, juce::Justification::centredLeft);
    g.drawText ("20 kHz", labels, juce::Justification::centredRight);
}
