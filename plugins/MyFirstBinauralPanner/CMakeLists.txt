# Binaural panner: places a source on a virtual head with interaural time and
# level differences plus air damping. Everything shared (formats, warning flags,
# the test harness) lives in cmake/WaivesPlugin.cmake.

set(BINAURAL_PANNER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstBinauralPanner
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstbinauralpanner"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfbp
    DESCRIPTION       "Binaural panner with ITD, ILD and air damping"
    CLAP_ID           "com.myaudiolab.myfirstbinauralpanner"
    CLAP_FEATURES     audio-effect stereo
    SOURCES           ${BINAURAL_PANNER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstBinauralPannerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${BINAURAL_PANNER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
