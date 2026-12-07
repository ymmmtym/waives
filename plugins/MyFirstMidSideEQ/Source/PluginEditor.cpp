#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <complex>

namespace
{
    const juce::Colour backgroundTop    { 0xff23222b };
    const juce::Colour backgroundBottom { 0xff0e0e13 };
    const juce::Colour midAccent        { 0xffc9a227 };
    const juce::Colour sideAccent       { 0xff4fa3a5 };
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
        slider.setColour (juce::Slider::rotarySliderFillColourId, midAccent);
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
        bool        side;
    };

    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::midLow,        "MID LOW",  "Mid Low",  "Low shelf on the mid signal.",           false },
        { ParamIDs::midHigh,       "MID HIGH", "Mid High", "High shelf on the mid signal.",          false },
        { ParamIDs::midFrequency,  "MID FREQ", "Mid Freq", "Hinge between the mid shelves.",         false },
        { ParamIDs::output,        "OUTPUT",   "Output",   "Output trim.",                           false },
        { ParamIDs::sideLow,       "SIDE LOW", "Side Low", "Low shelf on the side signal.",          true  },
        { ParamIDs::sideHigh,      "SIDE HIGH", "Side High", "High shelf on the side signal.",       true  },
        { ParamIDs::sideFrequency, "SIDE FREQ", "Side Freq", "Hinge between the side shelves.",      true  },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 7,
                   "the knob list and the attachments must stay the same length");

    constexpr int knobsPerRow = 4;

    juce::Rectangle<int> responseArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).removeFromTop (150).reduced (8);
    }

    // Magnitude of a normalised biquad at `frequency`, from its coefficients.
    double magnitude (const waives::dsp::Coefficients& coefficients, double frequency,
                      double sampleRate)
    {
        const auto omega = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;
        const std::complex<double> z1 = std::polar (1.0, -omega);
        const auto z2 = z1 * z1;

        const auto b0 = (double) coefficients[0];
        const auto b1 = (double) coefficients[1];
        const auto b2 = (double) coefficients[2];
        const auto a1 = (double) coefficients[3];
        const auto a2 = (double) coefficients[4];

        const auto numerator   = b0 + b1 * z1 + b2 * z2;
        const auto denominator = 1.0 + a1 * z1 + a2 * z2;

        return std::abs (numerator / denominator);
    }

    double shelfChainGainDb (double frequency, double sampleRate, double hinge,
                             double lowDb, double highDb)
    {
        constexpr double slope = 0.9;
        const auto low  = std::abs (lowDb) < 1.0e-4
                              ? waives::dsp::identity()
                              : waives::dsp::lowShelf (sampleRate, hinge, lowDb, slope);
        const auto high = std::abs (highDb) < 1.0e-4
                              ? waives::dsp::identity()
                              : waives::dsp::highShelf (sampleRate, hinge, highDb, slope);

        return juce::Decibels::gainToDecibels (magnitude (low, frequency, sampleRate)
                                                   * magnitude (high, frequency, sampleRate),
                                               -60.0);
    }
}

MyFirstMidSideEQAudioProcessorEditor::MyFirstMidSideEQAudioProcessorEditor (
        MyFirstMidSideEQAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (640, 430, 1100, 760);

    titleLabel.setText ("MyFirstMidSideEQ", juce::dontSendNotification);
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

        if (spec.side)
            knob.slider.setColour (juce::Slider::rotarySliderFillColourId, sideAccent);

        knob.slider.setComponentID (juce::String (spec.parameterID) + "Slider");
        knob.slider.setTitle (spec.title);
        knob.slider.setDescription (spec.description);
        knob.slider.setTooltip (spec.description);
        knob.slider.setWantsKeyboardFocus (true);

        // Double click returns the knob to the parameter's own default, so the
        // shortcut and the session state can never disagree.
        // getParameter() returns a RangedAudioParameter, which has
        // convertFrom0to1() and getDefaultValue(); the slider range is 0..1.
        if (auto* parameter = apvts.getParameter (spec.parameterID))
            knob.slider.setDoubleClickReturnValue (
                true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

        addAndMakeVisible (knob.label);
        addAndMakeVisible (knob.slider);

        attachments[index] = std::make_unique<SliderAttachment> (apvts, spec.parameterID,
                                                                 knob.slider);

        juce::Component::SafePointer<MyFirstMidSideEQAudioProcessorEditor> safeThis (this);
        knob.slider.onValueChange = [safeThis]
        {
            if (safeThis != nullptr)
                safeThis->repaint (responseArea (safeThis->getLocalBounds()));
        };
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, midAccent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (720, 470);
    startTimerHz (10);
}

MyFirstMidSideEQAudioProcessorEditor::~MyFirstMidSideEQAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstMidSideEQAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto response = responseArea (getLocalBounds());

    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawRoundedRectangle (response.toFloat(), 4.0f, 1.0f);
    g.drawHorizontalLine (response.getCentreY(), (float) response.getX(),
                          (float) response.getRight());

    drawResponse (g, response.reduced (8));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstMidSideEQAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (36);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    area.removeFromTop (150 + 8);

    const auto rows = (int) ((knobs.size() + (size_t) knobsPerRow - 1) / (size_t) knobsPerRow);
    const auto rowHeight = rows > 0 ? area.getHeight() / rows : area.getHeight();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto column = (int) index % knobsPerRow;
        const auto row    = (int) index / knobsPerRow;

        auto cell = juce::Rectangle<int> (area.getX() + column * (area.getWidth() / knobsPerRow),
                                          area.getY() + row * rowHeight,
                                          area.getWidth() / knobsPerRow,
                                          rowHeight).reduced (8);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstMidSideEQAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstMidSideEQAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}

void MyFirstMidSideEQAudioProcessorEditor::drawResponse (juce::Graphics& g,
                                                         juce::Rectangle<int> area) const
{
    if (area.getWidth() <= 0 || area.getHeight() <= 0)
        return;

    const auto sampleRate = processorRef.getCurrentSampleRate() > 0.0
                                ? processorRef.getCurrentSampleRate()
                                : 48000.0;
    const auto highestFrequency = juce::jmin (20000.0, sampleRate * 0.45);

    const auto midHinge  = knobs[2].slider.getValue();
    const auto sideHinge = knobs[6].slider.getValue();
    const auto midLow    = knobs[0].slider.getValue();
    const auto midHigh   = knobs[1].slider.getValue();
    const auto sideLow   = knobs[4].slider.getValue();
    const auto sideHigh  = knobs[5].slider.getValue();

    constexpr double lowestFrequency = 20.0;
    const auto scale = (float) area.getHeight() * 0.5f / 15.0f;
    const auto centreY = (float) area.getCentreY();

    juce::Path midCurve, sideCurve;

    const auto steps = juce::jmax (2, area.getWidth());

    for (int step = 0; step < steps; ++step)
    {
        const auto proportion = (double) step / (double) (steps - 1);
        const auto frequency = lowestFrequency
                                   * std::pow (highestFrequency / lowestFrequency, proportion);
        const auto x = (float) area.getX() + (float) step;

        const auto midDb = (float) shelfChainGainDb (frequency, sampleRate, midHinge,
                                                     midLow, midHigh);
        const auto sideDb = (float) shelfChainGainDb (frequency, sampleRate, sideHinge,
                                                      sideLow, sideHigh);

        const auto midY  = centreY - juce::jlimit (-15.0f, 15.0f, midDb) * scale;
        const auto sideY = centreY - juce::jlimit (-15.0f, 15.0f, sideDb) * scale;

        if (step == 0)
        {
            midCurve.startNewSubPath (x, midY);
            sideCurve.startNewSubPath (x, sideY);
        }
        else
        {
            midCurve.lineTo (x, midY);
            sideCurve.lineTo (x, sideY);
        }
    }

    g.setColour (sideAccent);
    g.strokePath (sideCurve, juce::PathStrokeType (1.6f));
    g.setColour (midAccent);
    g.strokePath (midCurve, juce::PathStrokeType (2.0f));

    auto labels = area;
    auto legend = labels.removeFromBottom (14);

    g.setColour (midAccent);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("MID", legend.removeFromLeft (34), juce::Justification::centredLeft);

    g.setColour (sideAccent);
    g.drawText ("SIDE", legend.removeFromLeft (40), juce::Justification::centredLeft);

    g.setColour (textSecondary);
    g.drawText ("20 Hz", legend, juce::Justification::centredLeft);
    g.drawText (juce::String (highestFrequency / 1000.0, 1) + " kHz", legend,
                juce::Justification::centredRight);
}
