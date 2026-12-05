# Six-stage all-pass phaser with feedback, stereo.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(PHASER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstPhaser
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstphaser"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfph
    DESCRIPTION       "Six-stage all-pass phaser with feedback"
    CLAP_ID           "com.myaudiolab.myfirstphaser"
    CLAP_FEATURES     audio-effect modulation stereo
    SOURCES           ${PHASER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstPhaserTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${PHASER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
