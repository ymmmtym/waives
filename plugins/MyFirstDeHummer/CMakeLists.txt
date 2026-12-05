# Mains hum remover: a cascade of narrow notches at the fundamental and its
# harmonics. Everything shared (formats, warning flags, the test harness) lives
# in cmake/WaivesPlugin.cmake.

set(DE_HUMMER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstDeHummer
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstdehummer"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfdh
    DESCRIPTION       "Mains hum remover with harmonic notches"
    CLAP_ID           "com.myaudiolab.myfirstdehummer"
    CLAP_FEATURES     audio-effect filter
    SOURCES           ${DE_HUMMER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstDeHummerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DE_HUMMER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
