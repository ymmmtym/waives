# Stereo notch filter: one RBJ notch per channel with adjustable depth.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(NOTCH_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstNotchFilter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstnotchfilter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfnt
    DESCRIPTION       "Stereo notch filter with adjustable frequency, Q and depth"
    CLAP_ID           "com.myaudiolab.myfirstnotchfilter"
    CLAP_FEATURES     audio-effect filter stereo
    SOURCES           ${NOTCH_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstNotchFilterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${NOTCH_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
