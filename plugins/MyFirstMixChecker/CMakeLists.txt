# Mix checker: a speaker simulation, mono fold and width control for checking
# a mix outside the main monitors. Everything shared lives in
# cmake/WaivesPlugin.cmake.

set(MIX_CHECKER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMixChecker
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmixchecker"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfmx
    DESCRIPTION       "Speaker simulation, mono fold and width monitor"
    CLAP_ID           "com.myaudiolab.myfirstmixchecker"
    CLAP_FEATURES     audio-effect stereo utility
    SOURCES           ${MIX_CHECKER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMixCheckerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MIX_CHECKER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
