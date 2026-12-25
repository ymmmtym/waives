# Adaptive EQ: three bands continuously nudged towards a target tonal balance.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(ADAPTIVE_EQ_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstAdaptiveEQ
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstadaptiveeq"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfae
    DESCRIPTION       "Three-band adaptive EQ that tracks a target tonal balance"
    CLAP_ID           "com.myaudiolab.myfirstadaptiveeq"
    CLAP_FEATURES     audio-effect eq dynamics stereo
    SOURCES           ${ADAPTIVE_EQ_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstAdaptiveEQTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${ADAPTIVE_EQ_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
