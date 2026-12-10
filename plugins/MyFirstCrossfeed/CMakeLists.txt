# Headphone crossfeed: fold a low-passed, delayed copy of each channel into the
# other one, so a stereo mix on headphones keeps a speaker-like centre image.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(CROSSFEED_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstCrossfeed
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstcrossfeed"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfcf
    DESCRIPTION       "Headphone crossfeed with adjustable amount, cutoff and delay"
    CLAP_ID           "com.myaudiolab.myfirstcrossfeed"
    CLAP_FEATURES     audio-effect stereo
    SOURCES           ${CROSSFEED_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstCrossfeedTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${CROSSFEED_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
