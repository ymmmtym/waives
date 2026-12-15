# Sidechain filter: a high pass and a low pass in series, built to shape the
# key (detector) signal of a compressor rather than the audio you hear.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(SIDECHAIN_FILTER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstSidechainFilter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstsidechainfilter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfsk
    DESCRIPTION       "Sidechain filter: high pass and low pass for a key signal"
    CLAP_ID           "com.myaudiolab.myfirstsidechainfilter"
    CLAP_FEATURES     audio-effect filter stereo
    SOURCES           ${SIDECHAIN_FILTER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstSidechainFilterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${SIDECHAIN_FILTER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
