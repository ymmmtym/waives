#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatTilt (float dbPerOctave, int)
    {
        return juce::String (dbPerOctave, 1) + " dB/oct";
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstSpectrumAnalyzerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::tilt, versionHint }, "Tilt",
        juce::NormalisableRange<float> { 0.0f, 9.0f, 0.1f }, 4.5f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatTilt)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::smoothing, versionHint }, "Smoothing",
        juce::NormalisableRange<float> { 0.0f, 95.0f, 0.1f }, 60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::peakHold, versionHint }, "Peak Hold", false));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstSpectrumAnalyzerAudioProcessor::MyFirstSpectrumAnalyzerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    tiltParameter      = apvts.getRawParameterValue (ParamIDs::tilt);
    smoothingParameter = apvts.getRawParameterValue (ParamIDs::smoothing);
    peakHoldParameter  = apvts.getRawParameterValue (ParamIDs::peakHold);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);

    smoothedBins.fill (waives::spectrum::Analyzer::minimumDb);
    heldPeaks.fill (waives::spectrum::Analyzer::minimumDb);
}

MyFirstSpectrumAnalyzerAudioProcessor::~MyFirstSpectrumAnalyzerAudioProcessor() = default;

//==============================================================================
void MyFirstSpectrumAnalyzerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    analyzer.reset();
    smoothedBins.fill (waives::spectrum::Analyzer::minimumDb);
    heldPeaks.fill (waives::spectrum::Analyzer::minimumDb);
}

void MyFirstSpectrumAnalyzerAudioProcessor::releaseResources()
{
}

bool MyFirstSpectrumAnalyzerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

bool MyFirstSpectrumAnalyzerAudioProcessor::pullSpectrum (
        std::array<float, waives::spectrum::numBins>& binsDb)
{
    std::array<float, waives::spectrum::numBins> raw {};

    if (! analyzer.pullSpectrum (raw))
        return false;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);
    const auto tilt = (double) tiltParameter->load();
    const auto smoothing = (double) smoothingParameter->load() * 0.01;
    const auto peakHold = peakHoldParameter->load() > 0.5f;

    for (int bin = 0; bin < waives::spectrum::numBins; ++bin)
    {
        const auto frequency = juce::jmax (20.0, (double) bin * sampleRate
                                                     / (double) waives::spectrum::fftSize);

        // Tilt everything around 1 kHz so a mix reads as a flat line instead of
        // a falling one; 0 dB/oct leaves the raw spectrum.
        const auto tiltDb = tilt * std::log2 (frequency / 1000.0);

        const auto target = raw[(size_t) bin] + (float) tiltDb;
        auto& smoothed = smoothedBins[(size_t) bin];
        smoothed = (float) (smoothing * (double) smoothed + (1.0 - smoothing) * (double) target);

        if (peakHold)
        {
            auto& peak = heldPeaks[(size_t) bin];
            peak = juce::jmax (peak, smoothed);
            binsDb[(size_t) bin] = peak;
        }
        else
        {
            heldPeaks[(size_t) bin] = waives::spectrum::Analyzer::minimumDb;
            binsDb[(size_t) bin] = smoothed;
        }
    }

    return true;
}

//==============================================================================
void MyFirstSpectrumAnalyzerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);

    analyzer.push (buffer, 0, buffer.getNumSamples(), buffer.getNumChannels());
}

void MyFirstSpectrumAnalyzerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);

    analyzer.push (buffer, 0, buffer.getNumSamples(), buffer.getNumChannels());
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstSpectrumAnalyzerAudioProcessor::createEditor()
{
    return new MyFirstSpectrumAnalyzerAudioProcessorEditor (*this);
}

bool MyFirstSpectrumAnalyzerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstSpectrumAnalyzerAudioProcessor::getName() const
{
    return "MyFirstSpectrumAnalyzer";
}

bool MyFirstSpectrumAnalyzerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstSpectrumAnalyzerAudioProcessor::producesMidi() const { return false; }
bool MyFirstSpectrumAnalyzerAudioProcessor::isMidiEffect() const { return false; }
double MyFirstSpectrumAnalyzerAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstSpectrumAnalyzerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstSpectrumAnalyzerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstSpectrumAnalyzerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstSpectrumAnalyzerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstSpectrumAnalyzerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstSpectrumAnalyzerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstSpectrumAnalyzerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstSpectrumAnalyzerAudioProcessor();
}
