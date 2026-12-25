# Multiband upward compressor: lifts quiet detail inside each band while the
# loud parts of the same band stay where they are. Everything shared (formats,
# warning flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(MULTIBAND_UPWARD_COMPRESSOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMultibandUpwardCompressor
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmultibandupwardcompressor"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mbup
    DESCRIPTION       "Three-band upward compressor that lifts quiet detail in each band"
    CLAP_ID           "com.myaudiolab.myfirstmultibandupwardcompressor"
    CLAP_FEATURES     audio-effect compressor
    SOURCES           ${MULTIBAND_UPWARD_COMPRESSOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils)

waives_add_plugin_tests(MyFirstMultibandUpwardCompressorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MULTIBAND_UPWARD_COMPRESSOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils)
