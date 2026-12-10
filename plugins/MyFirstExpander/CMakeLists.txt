# Downward expander: below the threshold the signal is attenuated by
# (ratio - 1) dB per dB, with a range clamp so quiet passages never vanish.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(EXPANDER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstExpander
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstexpander"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfxp
    DESCRIPTION       "Downward expander with soft knee, range clamp and gain reduction meter"
    CLAP_ID           "com.myaudiolab.myfirstexpander"
    CLAP_FEATURES     audio-effect dynamics stereo
    SOURCES           ${EXPANDER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstExpanderTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${EXPANDER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
