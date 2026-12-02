# Sibilance-controlled de-esser: splits the signal at a tunable frequency and
# only pulls the high band down. Everything shared (formats, warning flags, the
# test harness) lives in cmake/WaivesPlugin.cmake.

set(DE_ESSER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstDeEsser
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstdeesser"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfds
    DESCRIPTION       "De-esser with tunable split frequency and band listen"
    CLAP_ID           "com.myaudiolab.myfirstdeesser"
    CLAP_FEATURES     audio-effect filter compressor stereo
    SOURCES           ${DE_ESSER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstDeEsserTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DE_ESSER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
