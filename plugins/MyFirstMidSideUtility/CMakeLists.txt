# Mid/Side gain and monitoring utility: L/R -> M/S, trim each component,
# then fold back to L/R. Everything shared lives in cmake/WaivesPlugin.cmake.

set(MID_SIDE_UTILITY_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMidSideUtility
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmidsideutility"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfmu
    DESCRIPTION       "Mid/Side gain and monitoring utility with mid/side solo"
    CLAP_ID           "com.myaudiolab.myfirstmidsideutility"
    CLAP_FEATURES     audio-effect stereo utility
    SOURCES           ${MID_SIDE_UTILITY_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMidSideUtilityTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MID_SIDE_UTILITY_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
