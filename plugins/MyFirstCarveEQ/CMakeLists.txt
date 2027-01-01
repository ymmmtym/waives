# Sidechain-driven multiband dynamic EQ: each band pulls itself down only while
# the key signal is loud in that band, so two parts can share the same spectrum
# without a static EQ cut. Everything shared (formats, warning flags, the test
# harness) lives in cmake/WaivesPlugin.cmake.

set(CARVEEQ_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstCarveEQ
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstcarveeq"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfca
    DESCRIPTION       "Sidechain-driven multiband dynamic EQ"
    CLAP_ID           "com.myaudiolab.myfirstcarveeq"
    CLAP_FEATURES     audio-effect equalizer dynamics stereo
    SOURCES           ${CARVEEQ_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstCarveEQTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${CARVEEQ_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
