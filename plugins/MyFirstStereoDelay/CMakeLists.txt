# Stereo delay with ping-pong routing and a filtered feedback path. The delay
# line comes from shared/WaivesDsp.h; everything shared (formats, warning flags,
# the test harness) lives in cmake/WaivesPlugin.cmake.

set(STEREO_DELAY_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstStereoDelay
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirststereodelay"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfsd
    DESCRIPTION       "Stereo delay with ping-pong routing and filtered feedback"
    CLAP_ID           "com.myaudiolab.myfirststereodelay"
    CLAP_FEATURES     audio-effect delay stereo
    SOURCES           ${STEREO_DELAY_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstStereoDelayTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${STEREO_DELAY_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
