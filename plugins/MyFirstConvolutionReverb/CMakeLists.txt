# Convolution reverb: a generated stereo impulse response is convolved with the
# input in the frequency domain. Everything shared (formats, warning flags, the
# test harness) lives in cmake/WaivesPlugin.cmake.

set(CONVOLUTION_REVERB_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstConvolutionReverb
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstconvolutionreverb"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfcr
    DESCRIPTION       "Stereo convolution reverb with generated impulse responses"
    CLAP_ID           "com.myaudiolab.myfirstconvolutionreverb"
    CLAP_FEATURES     audio-effect reverb stereo
    SOURCES           ${CONVOLUTION_REVERB_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstConvolutionReverbTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${CONVOLUTION_REVERB_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
