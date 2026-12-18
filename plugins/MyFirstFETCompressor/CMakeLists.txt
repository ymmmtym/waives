# FET-style peak compressor: input drive into a fixed threshold, fast attack,
# program-dependent release and a sidechain high-pass. Everything shared
# (formats, warning flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(FET_COMPRESSOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstFETCompressor
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstfetcompressor"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mffc
    DESCRIPTION       "FET peak compressor with input drive and sidechain high-pass"
    CLAP_ID           "com.myaudiolab.myfirstfetcompressor"
    CLAP_FEATURES     audio-effect compressor
    SOURCES           ${FET_COMPRESSOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstFETCompressorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${FET_COMPRESSOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
