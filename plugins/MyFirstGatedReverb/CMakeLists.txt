# Gated reverb: pre-delay, tone, and a keyed gate with threshold / hold / release.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(GATED_REVERB_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstGatedReverb
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstgatedreverb"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfgr
    DESCRIPTION       "Gated reverb with pre-delay, tone and threshold / hold / release"
    CLAP_ID           "com.myaudiolab.myfirstgatedreverb"
    CLAP_FEATURES     audio-effect reverb gate stereo
    SOURCES           ${GATED_REVERB_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstGatedReverbTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${GATED_REVERB_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
