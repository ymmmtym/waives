# Stereo-linked noise gate with hysteresis, hold, sidechain filter and mix.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(NOISE_GATE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstNoiseGate
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstnoisegate"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfng
    DESCRIPTION       "Stereo-linked noise gate with hysteresis, hold and sidechain filter"
    CLAP_ID           "com.myaudiolab.myfirstnoisegate"
    CLAP_FEATURES     audio-effect gate stereo
    SOURCES           ${NOISE_GATE_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstNoiseGateTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${NOISE_GATE_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
