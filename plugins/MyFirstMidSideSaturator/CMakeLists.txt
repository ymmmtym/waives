# Mid/side saturator: independent drive for the mid and side signals, wrapped
# in an M/S encode/decode pair. Everything shared (formats, warning flags, the
# test harness) lives in cmake/WaivesPlugin.cmake.

set(MID_SIDE_SATURATOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMidSideSaturator
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmidsidesaturator"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mmsd
    DESCRIPTION       "Mid/side saturator with independent mid and side drive"
    CLAP_ID           "com.myaudiolab.myfirstmidsidesaturator"
    CLAP_FEATURES     audio-effect distortion stereo
    SOURCES           ${MID_SIDE_SATURATOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMidSideSaturatorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MID_SIDE_SATURATOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
