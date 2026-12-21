# Three-band downward expander: quiet detail below the threshold is pushed
# down, band by band, so bleed and noise floor can be reduced without gating
# the whole signal. Everything shared lives in cmake/WaivesPlugin.cmake.

set(MULTIBAND_EXPANDER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMultibandExpander
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmultibandexpander"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfxe
    DESCRIPTION       "Three-band downward expander for reducing bleed and noise"
    CLAP_ID           "com.myaudiolab.myfirstmultibandexpander"
    CLAP_FEATURES     audio-effect expander multiband stereo
    SOURCES           ${MULTIBAND_EXPANDER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMultibandExpanderTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MULTIBAND_EXPANDER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
