# Steep low-cut filter: a Butterworth high-pass cascade of up to four biquads,
# with a monitor that solos the band being removed.

set(LOW_CUT_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstLowCut
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstlowcut"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfcu
    DESCRIPTION       "Steep low-cut filter with Butterworth slopes and a removed-band monitor"
    CLAP_ID           "com.myaudiolab.myfirstlowcut"
    CLAP_FEATURES     audio-effect filter stereo utility
    SOURCES           ${LOW_CUT_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstLowCutTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${LOW_CUT_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
