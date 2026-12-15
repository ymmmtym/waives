# Mono-compatible pseudo-stereo: a delayed, high-passed copy of the mid signal
# is added to one channel and subtracted from the other. Everything shared
# (formats, warning flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(PSEUDO_STEREO_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstPseudoStereo
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstpseudostereo"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mpps
    DESCRIPTION       "Mono-compatible pseudo-stereo widener"
    CLAP_ID           "com.myaudiolab.myfirstpseudostereo"
    CLAP_FEATURES     audio-effect stereo enhancer utility
    SOURCES           ${PSEUDO_STEREO_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstPseudoStereoTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${PSEUDO_STEREO_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
