# Declipper: rebuilds the peaks of hard-clipped material with a cubic Hermite
# curve fitted to the unclipped neighbours. Everything shared (formats, warning
# flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(DECLIPPER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstDeclipper
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstdeclipper"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfdp
    DESCRIPTION       "Clipping restoration that rebuilds clipped peaks"
    CLAP_ID           "com.myaudiolab.myfirstdeclipper"
    CLAP_FEATURES     audio-effect restoration stereo
    SOURCES           ${DECLIPPER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstDeclipperTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DECLIPPER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
