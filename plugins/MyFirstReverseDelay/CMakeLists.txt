# Reverse delay: two crossfaded taps sweep backwards through a shared window so
# the repeats play in reverse. Everything shared (formats, warning flags, the
# test harness) lives in cmake/WaivesPlugin.cmake.

set(REVERSE_DELAY_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstReverseDelay
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstreversedelay"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfrd
    DESCRIPTION       "Reverse delay with two crossfaded taps and stereo spread"
    CLAP_ID           "com.myaudiolab.myfirstreversedelay"
    CLAP_FEATURES     audio-effect delay stereo
    SOURCES           ${REVERSE_DELAY_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstReverseDelayTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${REVERSE_DELAY_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
