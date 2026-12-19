# Mixing channel strip: input trim, HPF, three-band EQ and a soft-knee
# compressor in one insert. Everything shared (formats, warning flags, the test
# harness) lives in cmake/WaivesPlugin.cmake.

set(CHANNEL_STRIP_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstChannelStrip
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstchannelstrip"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfcs
    DESCRIPTION       "Channel strip: HPF, three-band EQ and soft-knee compressor"
    CLAP_ID           "com.myaudiolab.myfirstchannelstrip"
    CLAP_FEATURES     audio-effect equalizer compressor
    SOURCES           ${CHANNEL_STRIP_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstChannelStripTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${CHANNEL_STRIP_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
