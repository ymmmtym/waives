# Tape stop: the read head slows to a halt and spins back up to speed.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(TAPESTOP_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstTapeStop
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirsttapestop"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mtsp
    DESCRIPTION       "Tape stop and spin-up effect with an adjustable ramp"
    CLAP_ID           "com.myaudiolab.myfirsttapestop"
    CLAP_FEATURES     audio-effect stereo
    SOURCES           ${TAPESTOP_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstTapeStopTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${TAPESTOP_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
