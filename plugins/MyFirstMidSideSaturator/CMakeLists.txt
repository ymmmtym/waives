# Mid/side saturator: the stereo signal is encoded to mid/side, each part is
# shaped with its own drive and the result is decoded back. Everything shared
# lives in cmake/WaivesPlugin.cmake.

set(MID_SIDE_SATURATOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMidSideSaturator
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmidsidesaturator"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfss
    DESCRIPTION       "Mid/side saturator with independent mid and side drive"
    CLAP_ID           "com.myaudiolab.myfirstmidsidesaturator"
    CLAP_FEATURES     audio-effect stereo distortion
    SOURCES           ${MID_SIDE_SATURATOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMidSideSaturatorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MID_SIDE_SATURATOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
