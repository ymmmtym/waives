# Bit crusher: bit-depth quantisation, sample-and-hold downsampling, drive,
# tone and mix. Everything shared (formats, warning flags, the test harness)
# lives in cmake/WaivesPlugin.cmake.

set(BITCRUSHER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstBitCrusher
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstbitcrusher"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfbt
    DESCRIPTION       "Bit crusher with bit-depth and sample-rate reduction"
    CLAP_ID           "com.myaudiolab.myfirstbitcrusher"
    CLAP_FEATURES     audio-effect distortion stereo
    SOURCES           ${BITCRUSHER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstBitCrusherTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${BITCRUSHER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
