# Stereo-linked compressor with soft knee, attack/release ballistics and a
# parallel mix. Everything shared (formats, warning flags, the test harness)
# lives in cmake/WaivesPlugin.cmake.

set(COMPRESSOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstCompressor
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstcompressor"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfcp
    DESCRIPTION       "Stereo-linked compressor with soft knee and parallel mix"
    CLAP_ID           "com.myaudiolab.myfirstcompressor"
    CLAP_FEATURES     audio-effect compressor stereo
    SOURCES           ${COMPRESSOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstCompressorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${COMPRESSOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
