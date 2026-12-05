#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff20222c };
    const juce::Colour backgroundBottom { 0xff0e0f15 };
    const juce::Colour accent           { 0xffe0a458 };
    const juce::Colour accentDim        { 0xff7a5a30 };
    const juce::Colour textPrimary      { 0xfff1ede6 };
    const juce::Colour textSecondary    { 0xff9a958c };

    constexpr float maximumReductionDb = 24.0f;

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
        { ParamIDs::harmonics, "HARMONICS", "Harmonics", "How many mains harmonics are notched, including the fundamental." },
        { ParamIDs::q,         "Q",         "Q",         "Notch sharpness. Higher values leave more of the signal untouched." },
        { ParamIDs::depth,     "DEPTH",     "Depth",     "How much of the notched signal is mixed back in." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 3,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> meterArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        return area.removeFromBottom (58).removeFromLeft (300);
    }
}

MyFirstDeHummerAudioProcessorEditor::MyFirstDeHummerAudioProcessorEditor (
        MyFirstDeHummerAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (640, 360, 1100, 700);

    titleLabel.setText ("MyFirstDeHummer", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setText ("MAINS HUM REMOVER", juce::dontSendNotification);
    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.5f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    reductionLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    reductionLabel.setColour (juce::Label::textColourId, textSecondary);
    reductionLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (reductionLabel);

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
    }

    styleKnobLabel (mainsLabel, "MAINS");
    addAndMakeVisible (mainsLabel);

    mainsBox.setComponentID ("mainsBox");
    mainsBox.setTitle ("Mains");
    mainsBox.setDescription ("Mains frequency: 50 Hz or 60 Hz.");
    mainsBox.setTooltip ("Mains frequency: 50 Hz or 60 Hz.");
    mainsBox.setColour (juce::ComboBox::backgroundColourId, juce::Colours::transparentBlack);
    mainsBox.setColour (juce::ComboBox::textColourId, textPrimary);
    mainsBox.setColour (juce::ComboBox::outlineColourId, textSecondary.withAlpha (0.5f));
    mainsBox.setColour (juce::ComboBox::arrowColourId, accent);
    // ComboBoxParameterAttachment drives an existing item list; it does not
    // build one, so the choices come from the parameter itself.
    if (auto* parameter = apvts.getParameter (ParamIDs::mains))
        mainsBox.addItemList (parameter->getAllValueStrings(), 1);
    addAndMakeVisible (mainsBox);
    mainsAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::mains, mainsBox);

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (640, 360);
    startTimerHz (30);
}

MyFirstDeHummerAudioProcessorEditor::~MyFirstDeHummerAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstDeHummerAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto meter = meterArea (getLocalBounds());
    meter.removeFromTop (14);

    g.setColour (textSecondary.withAlpha (0.35f));
    g.drawRoundedRectangle (meter.toFloat(), 4.0f, 1.0f);

    drawReduction (g, meter.reduced (2));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 74, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstDeHummerAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (58);
    auto meterColumn = footer.removeFromLeft (300);
    reductionLabel.setBounds (meterColumn.removeFromTop (14));
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    infoLabel.setBounds (area.removeFromTop (22));

    // Three knobs and the mains selector share one row.
    constexpr int columns = 4;
    const auto cellWidth = area.getWidth() / columns;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = juce::Rectangle<int> (area.getX() + (int) index * cellWidth,
                                          area.getY(), cellWidth, area.getHeight()).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }

    auto mainsCell = juce::Rectangle<int> (area.getX() + 3 * cellWidth,
                                           area.getY(), cellWidth, area.getHeight()).reduced (6);
    mainsLabel.setBounds (mainsCell.removeFromTop (16));
    mainsBox.setBounds (mainsCell.withSizeKeepingCentre (juce::jmin (140, mainsCell.getWidth()), 26));
}

//==============================================================================
void MyFirstDeHummerAudioProcessorEditor::timerCallback()
{
    const auto reduction = processorRef.getHumReductionDb();
    reductionDisplay = juce::jmax (reduction, reductionDisplay * 0.82f);

    updateInfoLabel();
    repaint (meterArea (getLocalBounds()));
}

void MyFirstDeHummerAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto mains = apvts.getRawParameterValue (ParamIDs::mains)->load() > 0.5f ? 60 : 50;
    const auto harmonics = (int) apvts.getRawParameterValue (ParamIDs::harmonics)->load();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (mains) + " Hz x " + juce::String (harmonics)
                           : "not prepared",
                       juce::dontSendNotification);

    reductionLabel.setText ("HUM REMOVED  -" + juce::String (reductionDisplay, 1) + " dB",
                            juce::dontSendNotification);
}

void MyFirstDeHummerAudioProcessorEditor::drawReduction (juce::Graphics& g,
                                                         juce::Rectangle<int> area) const
{
    const auto proportion = juce::jlimit (0.0f, 1.0f, reductionDisplay / maximumReductionDb);

    g.setColour (accentDim.withAlpha (0.4f));
    g.fillRoundedRectangle (area.toFloat(), 3.0f);

    if (proportion > 0.0f)
    {
        auto filled = area.toFloat();
        filled.setWidth (filled.getWidth() * proportion);
        g.setColour (accent);
        g.fillRoundedRectangle (filled, 3.0f);
    }
}
