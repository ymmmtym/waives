# Upward compressor: lifts quiet material towards the threshold while leaving
# peaks alone. Everything shared (formats, warning flags, the test harness)
# lives in cmake/WaivesPlugin.cmake.

set(UPWARD_COMPRESSOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstUpwardCompressor
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstupwardcompressor"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfuc
    DESCRIPTION       "Upward compressor that lifts quiet detail without touching peaks"
    CLAP_ID           "com.myaudiolab.myfirstupwardcompressor"
    CLAP_FEATURES     audio-effect compressor
    SOURCES           ${UPWARD_COMPRESSOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstUpwardCompressorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${UPWARD_COMPRESSOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
