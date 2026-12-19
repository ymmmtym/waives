# Splits the input into its transient and steady (tonal) parts and lets each be
# gained independently. Everything shared (formats, warning flags, the test
# harness) lives in cmake/WaivesPlugin.cmake.

set(TRANSIENT_EQ_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstTransientEQ
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirsttransienteq"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mteq
    DESCRIPTION       "Transient / tonal split EQ with independent gains"
    CLAP_ID           "com.myaudiolab.myfirsttransienteq"
    CLAP_FEATURES     audio-effect equalizer dynamics stereo
    SOURCES           ${TRANSIENT_EQ_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstTransientEQTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${TRANSIENT_EQ_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
