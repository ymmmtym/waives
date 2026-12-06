# Mid/side EQ: independent low and high shelves on the mid and the side signal,
# each with its own hinge frequency. Everything shared lives in
# cmake/WaivesPlugin.cmake.

set(MID_SIDE_EQ_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMidSideEQ
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmidsideeq"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfms
    DESCRIPTION       "Mid/side EQ with independent low and high shelves per channel"
    CLAP_ID           "com.myaudiolab.myfirstmidsideeq"
    CLAP_FEATURES     audio-effect equalizer stereo
    SOURCES           ${MID_SIDE_EQ_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMidSideEQTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MID_SIDE_EQ_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
