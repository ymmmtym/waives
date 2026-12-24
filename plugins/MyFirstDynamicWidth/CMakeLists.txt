# Dynamic stereo width: a mid/side widener whose width follows the side level.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(DYNAMIC_WIDTH_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstDynamicWidth
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstdynamicwidth"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfdw
    DESCRIPTION       "Stereo width that opens up quiet material and stays tight on loud transients"
    CLAP_ID           "com.myaudiolab.myfirstdynamicwidth"
    CLAP_FEATURES     audio-effect stereo mastering
    SOURCES           ${DYNAMIC_WIDTH_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstDynamicWidthTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DYNAMIC_WIDTH_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
