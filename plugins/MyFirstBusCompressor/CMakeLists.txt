# Stereo-linked bus compressor: soft knee, attack / release, makeup and mix.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(BUS_COMPRESSOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstBusCompressor
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstbuscompressor"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfbc
    DESCRIPTION       "Stereo-linked bus compressor with soft knee and mix"
    CLAP_ID           "com.myaudiolab.myfirstbuscompressor"
    CLAP_FEATURES     audio-effect compressor stereo
    SOURCES           ${BUS_COMPRESSOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstBusCompressorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${BUS_COMPRESSOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
