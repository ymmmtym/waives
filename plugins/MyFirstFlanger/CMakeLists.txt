# Stereo flanger: a modulated short delay with feedback. Everything shared
# (formats, warning flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(FLANGER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstFlanger
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstflanger"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mffl
    DESCRIPTION       "Stereo flanger with feedback and quadrature modulation"
    CLAP_ID           "com.myaudiolab.myfirstflanger"
    CLAP_FEATURES     audio-effect modulation stereo
    SOURCES           ${FLANGER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstFlangerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${FLANGER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
