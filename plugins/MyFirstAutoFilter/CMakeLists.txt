# Resonant multimode filter driven by an envelope follower and an LFO.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(AUTO_FILTER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstAutoFilter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstautofilter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfaf
    DESCRIPTION       "Resonant multimode auto-filter with envelope and LFO"
    CLAP_ID           "com.myaudiolab.myfirstautofilter"
    CLAP_FEATURES     audio-effect filter stereo
    SOURCES           ${AUTO_FILTER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstAutoFilterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${AUTO_FILTER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
