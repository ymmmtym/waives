# Channel vocoder with an internal saw/square/noise carrier. Twenty band-pass
# filters transfer the modulator's spectral envelope onto the carrier, so a voice
# or drum loop becomes a robotic, pitched version of itself without a side-chain.
# Shared formats, warning flags and the test harness live in
# cmake/WaivesPlugin.cmake.

set(VOCODER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstVocoder
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstvocoder"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfvc
    DESCRIPTION       "Channel vocoder with an internal saw, square or noise carrier"
    CLAP_ID           "com.myaudiolab.myfirstvocoder"
    CLAP_FEATURES     audio-effect vocoder stereo
    SOURCES           ${VOCODER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstVocoderTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${VOCODER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
