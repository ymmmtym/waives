# Stereo-linked noise gate: hysteresis, hold and a detector high-pass so
# rumble does not open it. Everything shared lives in cmake/WaivesPlugin.cmake.

set(NOISE_GATE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstNoiseGate
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstnoisegate"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfng
    DESCRIPTION       "Stereo-linked noise gate with hysteresis, hold and detector high-pass"
    CLAP_ID           "com.myaudiolab.myfirstnoisegate"
    CLAP_FEATURES     audio-effect gate expander stereo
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
