# Monophonic pitch correction: an MPM pitch tracker feeding a two-tap
# granular shifter. Everything shared lives in cmake/WaivesPlugin.cmake.

set(AUTO_TUNE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstAutoTune
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstautotune"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfat
    DESCRIPTION       "Monophonic pitch correction with key/scale snapping and a retune control"
    CLAP_ID           "com.myaudiolab.myfirstautotune"
    CLAP_FEATURES     audio-effect pitch-shifter
    SOURCES           ${AUTO_TUNE_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstAutoTuneTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${AUTO_TUNE_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
