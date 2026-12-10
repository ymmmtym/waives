#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatHertz (float hertz, int)
    {
        return juce::String (hertz, 1) + " Hz";
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstTunerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::reference, versionHint }, "Reference",
        juce::NormalisableRange<float> { 415.0f, 466.0f, 0.1f }, 440.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::mute, versionHint }, "Mute Output", false));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstTunerAudioProcessor::MyFirstTunerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    referenceParameter = apvts.getRawParameterValue (ParamIDs::reference);
    muteParameter      = apvts.getRawParameterValue (ParamIDs::mute);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstTunerAudioProcessor::~MyFirstTunerAudioProcessor() = default;

//==============================================================================
void MyFirstTunerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const auto window = juce::jlimit (1024, waives::tuner::maxAnalysisWindow,
                                      (int) std::lround (sampleRate / 23.4));

    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);
    analysisWindow.store (std::min (window, ringCapacity), std::memory_order_relaxed);

    inputFifo.reset ();
    inputBuffer.fill (0.0f);
}

void MyFirstTunerAudioProcessor::releaseResources()
{
}

bool MyFirstTunerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstTunerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstTunerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstTunerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                  bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    // The tuner keeps working while the host bypasses it: only the output is
    // affected by mute and bypass, never the analysis.
    const auto left  = buffer.getReadPointer (0);
    const auto right = numChannels > 1 ? buffer.getReadPointer (1) : left;

    int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
    inputFifo.prepareToWrite (numSamples, start1, size1, start2, size2);

    auto write = [this, left, right] (int fifoStart, int audioOffset, int size)
    {
        for (int i = 0; i < size; ++i)
            inputBuffer[(size_t) (fifoStart + i)] =
                0.5f * (left[audioOffset + i] + right[audioOffset + i]);
    };

    write (start1, 0, size1);
    write (start2, size1, size2);
    inputFifo.finishedWrite (size1 + size2);

    const auto mute = ! forceBypass && bypassParameter->load() < 0.5f
                           && muteParameter->load() > 0.5f;

    if (mute)
        buffer.clear();
}

//==============================================================================
waives::tuner::Reading MyFirstTunerAudioProcessor::readPitch()
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);
    const auto window = analysisWindow.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0 || window <= 0)
        return {};

    auto ready = inputFifo.getNumReady ();

    if (ready < window)
        return {};

    // Discard everything older than the newest window: a long gap between
    // editor repaints must not leave stale audio at the head of the FIFO.
    if (ready > window)
    {
        int drop1 = 0, dropSize1 = 0, drop2 = 0, dropSize2 = 0;
        inputFifo.prepareToRead (ready - window, drop1, dropSize1, drop2, dropSize2);
        inputFifo.finishedRead (dropSize1 + dropSize2);
        ready = inputFifo.getNumReady ();
    }

    // The analysis runs on the message thread, so keep the copy off the stack.
    static thread_local std::array<float, (size_t) ringCapacity> scratch {};
    int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
    inputFifo.prepareToRead (ready, start1, size1, start2, size2);

    for (int i = 0; i < size1; ++i)
        scratch[(size_t) i] = inputBuffer[(size_t) (start1 + i)];

    for (int i = 0; i < size2; ++i)
        scratch[(size_t) (size1 + i)] = inputBuffer[(size_t) (start2 + i)];

    inputFifo.finishedRead (size1 + size2);

    return waives::tuner::analyse (scratch.data(), window, sampleRate,
                                   (double) referenceParameter->load());
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstTunerAudioProcessor::createEditor()
{
    return new MyFirstTunerAudioProcessorEditor (*this);
}

bool MyFirstTunerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstTunerAudioProcessor::getName() const
{
    return "MyFirstTuner";
}

bool MyFirstTunerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstTunerAudioProcessor::producesMidi() const { return false; }
bool MyFirstTunerAudioProcessor::isMidiEffect() const { return false; }
double MyFirstTunerAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstTunerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstTunerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstTunerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstTunerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstTunerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstTunerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstTunerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstTunerAudioProcessor();
}
