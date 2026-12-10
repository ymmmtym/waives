# Granular delay: a pool of fixed voices reads Hann-windowed grains from one
# ring buffer, so the pitch of each grain can differ from the playback speed.
# The ring buffer comes from shared/WaivesDsp.h; everything shared (formats,
# warning flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(GRANULAR_DELAY_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstGranularDelay
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstgranulardelay"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfgd
    DESCRIPTION       "Granular delay with sprayed grains, pitch and stereo spread"
    CLAP_ID           "com.myaudiolab.myfirstgranulardelay"
    CLAP_FEATURES     audio-effect delay granular pitch-shifter stereo
    SOURCES           ${GRANULAR_DELAY_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstGranularDelayTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${GRANULAR_DELAY_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
