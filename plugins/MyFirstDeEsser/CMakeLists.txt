# Split-band de-esser: the high band above the split frequency is compressed
# against the sibilant, the low band is left alone.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(DE_ESSER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstDeEsser
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstdeesser"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfde
    DESCRIPTION       "Split-band de-esser for taming sibilance"
    CLAP_ID           "com.myaudiolab.myfirstdeesser"
    CLAP_FEATURES     audio-effect compressor stereo
    SOURCES           ${DE_ESSER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstDeEsserTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DE_ESSER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
