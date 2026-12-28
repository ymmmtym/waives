# Riser: a repeating upward sweep generator (noise / tone through a resonant
# band pass) for transitions. Everything shared (formats, warning flags, the
# test harness) lives in cmake/WaivesPlugin.cmake.

set(RISER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstRiser
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstriser"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfrr
    DESCRIPTION       "Riser: repeating upward sweep generator for transitions"
    CLAP_ID           "com.myaudiolab.myfirstriser"
    CLAP_FEATURES     audio-effect generator stereo
    SOURCES           ${RISER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstRiserTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${RISER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
