# Two-voice granular harmonizer: independent intervals and levels per voice.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(HARMONIZER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstHarmonizer
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstharmonizer"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfhm
    DESCRIPTION       "Two-voice harmonizer with independent intervals and levels"
    CLAP_ID           "com.myaudiolab.myfirstharmonizer"
    CLAP_FEATURES     audio-effect pitch-shifter stereo
    SOURCES           ${HARMONIZER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstHarmonizerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${HARMONIZER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
