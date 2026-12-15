# Shimmer reverb: a four-line FDN whose tail is fed back through an octave-up
# granular shifter, so each pass adds a higher harmonic layer. Everything
# shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(SHIMMER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstShimmerReverb
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstshimmerreverb"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfsr
    DESCRIPTION       "Shimmer reverb with an octave-up feedback tail"
    CLAP_ID           "com.myaudiolab.myfirstshimmerreverb"
    CLAP_FEATURES     audio-effect reverb stereo
    SOURCES           ${SHIMMER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstShimmerReverbTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${SHIMMER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
