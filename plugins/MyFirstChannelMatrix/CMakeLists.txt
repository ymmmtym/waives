# Channel matrix: a 2x2 routing mixer (L/R to L/R) with per-input polarity,
# output trim and a host-aware bypass. Everything shared lives in
# cmake/WaivesPlugin.cmake.

set(CHANNEL_MATRIX_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstChannelMatrix
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstchannelmatrix"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mchm
    DESCRIPTION       "Channel matrix: 2x2 routing, polarity and output trim"
    CLAP_ID           "com.myaudiolab.myfirstchannelmatrix"
    CLAP_FEATURES     audio-effect stereo utility
    SOURCES           ${CHANNEL_MATRIX_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstChannelMatrixTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${CHANNEL_MATRIX_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
