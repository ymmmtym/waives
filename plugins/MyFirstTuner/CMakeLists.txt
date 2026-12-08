# Chromatic tuner: NSDF pitch detection on the message thread, audio passes
# through untouched. Everything shared lives in cmake/WaivesPlugin.cmake.

set(TUNER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstTuner
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirsttuner"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mftu
    DESCRIPTION       "Chromatic tuner with configurable A4 reference"
    CLAP_ID           "com.myaudiolab.myfirsttuner"
    CLAP_FEATURES     audio-effect analyzer utility stereo
    SOURCES           ${TUNER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils)

waives_add_plugin_tests(MyFirstTunerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${TUNER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils)
