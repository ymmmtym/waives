# Stereo vectorscope (goniometer): read-only meter that plots the mid/side
# rotated Lissajous figure and reports correlation and width.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(GONIOMETER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstGoniometer
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstgoniometer"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfgo
    DESCRIPTION       "Stereo vectorscope with correlation and width meters"
    CLAP_ID           "com.myaudiolab.myfirstgoniometer"
    CLAP_FEATURES     audio-effect stereo analyzer
    SOURCES           ${GONIOMETER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstGoniometerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${GONIOMETER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
