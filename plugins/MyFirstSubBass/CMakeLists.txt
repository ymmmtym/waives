# Subharmonic generator: a zero-crossing flip-flop turns the low band into an
# octave-down square, which a two-stage low-pass turns into a clean sub. Shared
# formats, warning flags and the test harness live in cmake/WaivesPlugin.cmake.

set(SUB_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstSubBass
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstsubbass"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfsb
    DESCRIPTION       "Subharmonic generator: adds an octave-down sub bass"
    CLAP_ID           "com.myaudiolab.myfirstsubbass"
    CLAP_FEATURES     audio-effect filter stereo
    SOURCES           ${SUB_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstSubBassTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${SUB_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
