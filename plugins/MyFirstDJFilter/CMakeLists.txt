# Bipolar performance filter: one knob sweeps a resonant low-pass closed and
# a high-pass open. Everything shared (formats, warning flags, the test
# harness) lives in cmake/WaivesPlugin.cmake.

set(DJFILTER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstDJFilter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstdjfilter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfdj
    DESCRIPTION       "Bipolar performance filter with resonance and slope"
    CLAP_ID           "com.myaudiolab.myfirstdjfilter"
    CLAP_FEATURES     audio-effect filter
    SOURCES           ${DJFILTER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstDJFilterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DJFILTER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
