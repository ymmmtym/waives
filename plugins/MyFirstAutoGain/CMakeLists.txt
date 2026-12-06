# RMS level matcher: a linked detector drives one slow gain toward a target
# level. Everything shared lives in cmake/WaivesPlugin.cmake.

set(AUTO_GAIN_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstAutoGain
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstautogain"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfag
    DESCRIPTION       "RMS level matcher with a target level, gain limit and gate"
    CLAP_ID           "com.myaudiolab.myfirstautogain"
    CLAP_FEATURES     audio-effect utility stereo
    SOURCES           ${AUTO_GAIN_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstAutoGainTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${AUTO_GAIN_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
