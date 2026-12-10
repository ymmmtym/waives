# Sidechain ducker: pulls the main signal down whenever a key signal crosses the
# threshold, with hold, attack and release. Everything shared (formats, warning
# flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(DUCKER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstDucker
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstducker"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfdu
    DESCRIPTION       "Sidechain ducker with hold, attack and release"
    CLAP_ID           "com.myaudiolab.myfirstducker"
    CLAP_FEATURES     audio-effect compressor utility stereo
    SOURCES           ${DUCKER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstDuckerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DUCKER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
