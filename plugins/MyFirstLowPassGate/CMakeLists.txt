# Vactrol low-pass gate: one opto envelope drives both the level and the
# corner. Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(LOWPASSGATE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstLowPassGate
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstlowpassgate"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mlpg
    DESCRIPTION       "Vactrol low-pass gate: coupled VCA and filter driven by one opto envelope"
    CLAP_ID           "com.myaudiolab.myfirstlowpassgate"
    CLAP_FEATURES     audio-effect filter dynamics
    SOURCES           ${LOWPASSGATE_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstLowPassGateTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${LOWPASSGATE_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
