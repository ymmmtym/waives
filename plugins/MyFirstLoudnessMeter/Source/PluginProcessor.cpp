#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    // Hosts (and the CLAP validator) require value -> text -> value -> text to be
    // stable, so the parameter formats itself.
    juce::String formatLufs (float lufs, int) { return juce::String (lufs, 1) + " LUFS"; }

    float parseLufs (const juce::String& text)
    {
        return text.trim().getFloatValue();
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstLoudnessMeterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::target, 1 }, "Target",
        juce::NormalisableRange<float> { -36.0f, -5.0f, 0.1f }, -14.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatLufs)
            .withValueFromStringFunction (parseLufs)));

    return layout;
}

MyFirstLoudnessMeterAudioProcessor::MyFirstLoudnessMeterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
}

MyFirstLoudnessMeterAudioProcessor::~MyFirstLoudnessMeterAudioProcessor() = default;

//==============================================================================
void MyFirstLoudnessMeterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    meter.prepare (sampleRate, juce::jmax (1, getTotalNumInputChannels()));
    resetRequested.store (false, std::memory_order_relaxed);
}

void MyFirstLoudnessMeterAudioProcessor::releaseResources()
{
}

bool MyFirstLoudnessMeterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstLoudnessMeterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    measure (buffer);
}

void MyFirstLoudnessMeterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    // The plugin never alters the audio, so a host bypass keeps the meters live
    // instead of freezing them at the last value.
    juce::ignoreUnused (midiMessages);
    measure (buffer);
}

void MyFirstLoudnessMeterAudioProcessor::measure (juce::AudioBuffer<float>& buffer)
{
    if (buffer.getNumSamples() <= 0 || buffer.getNumChannels() <= 0)
        return;

    if (resetRequested.exchange (false, std::memory_order_relaxed))
        meter.resetIntegrated();

    meter.process (buffer.getArrayOfReadPointers(),
                   buffer.getNumChannels(),
                   buffer.getNumSamples());
}

//==============================================================================
float MyFirstLoudnessMeterAudioProcessor::getMomentaryLufs() const noexcept
{
    return meter.getMomentaryLufs();
}

float MyFirstLoudnessMeterAudioProcessor::getShortTermLufs() const noexcept
{
    return meter.getShortTermLufs();
}

float MyFirstLoudnessMeterAudioProcessor::getIntegratedLufs() const noexcept
{
    return meter.getIntegratedLufs();
}

float MyFirstLoudnessMeterAudioProcessor::readPeakDb() noexcept
{
    return meter.readPeakDb();
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstLoudnessMeterAudioProcessor::createEditor()
{
    return new MyFirstLoudnessMeterAudioProcessorEditor (*this);
}

bool MyFirstLoudnessMeterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstLoudnessMeterAudioProcessor::getName() const
{
    return "MyFirstLoudnessMeter";
}

bool MyFirstLoudnessMeterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstLoudnessMeterAudioProcessor::producesMidi() const { return false; }
bool MyFirstLoudnessMeterAudioProcessor::isMidiEffect() const { return false; }
double MyFirstLoudnessMeterAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstLoudnessMeterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstLoudnessMeterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstLoudnessMeterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstLoudnessMeterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstLoudnessMeterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstLoudnessMeterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstLoudnessMeterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstLoudnessMeterAudioProcessor();
}
