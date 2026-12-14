# Karaoke centre remover: a band-limited centre channel is subtracted from the
# mid signal, leaving the side signal (and the outer bass and treble bands)
# intact. Everything shared lives in cmake/WaivesPlugin.cmake.

set(KARAOKE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstKaraoke
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstkaraoke"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mkar
    DESCRIPTION       "Band-limited centre remover and centre isolator"
    CLAP_ID           "com.myaudiolab.myfirstkaraoke"
    CLAP_FEATURES     audio-effect stereo utility
    SOURCES           ${KARAOKE_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstKaraokeTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${KARAOKE_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
