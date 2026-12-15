# Three-band isolator: Linkwitz-Riley crossovers with per-band gain, kill
# switches and an output trim. Everything shared (formats, warning flags, the
# test harness) lives in cmake/WaivesPlugin.cmake.

set(ISOLATOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstIsolator
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstisolator"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfis
    DESCRIPTION       "Three-band isolator with Linkwitz-Riley crossovers and kill switches"
    CLAP_ID           "com.myaudiolab.myfirstisolator"
    CLAP_FEATURES     audio-effect eq filter stereo
    SOURCES           ${ISOLATOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstIsolatorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${ISOLATOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
