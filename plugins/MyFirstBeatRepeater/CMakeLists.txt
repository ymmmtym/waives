# Tempo-synced beat repeater: captures a slice of the input on a musical grid
# and loops it. Everything shared (formats, warning flags, the test harness)
# lives in cmake/WaivesPlugin.cmake.

set(BEATREPEATER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstBeatRepeater
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstbeatrepeater"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfbr
    DESCRIPTION       "Tempo-synced beat repeater / stutter"
    CLAP_ID           "com.myaudiolab.myfirstbeatrepeater"
    CLAP_FEATURES     audio-effect stereo
    SOURCES           ${BEATREPEATER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstBeatRepeaterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${BEATREPEATER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
