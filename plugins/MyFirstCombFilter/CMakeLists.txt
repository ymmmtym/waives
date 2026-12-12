# Tuned feedback comb filter: a fractional delay tuned to a musical frequency,
# with damping in the feedback loop and a polarity switch that moves the peaks.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(COMB_FILTER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstCombFilter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstcombfilter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfco
    DESCRIPTION       "Tuned feedback comb filter with damping and polarity"
    CLAP_ID           "com.myaudiolab.myfirstcombfilter"
    CLAP_FEATURES     audio-effect filter stereo
    SOURCES           ${COMB_FILTER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstCombFilterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${COMB_FILTER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
