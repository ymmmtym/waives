# General-purpose saturator: drive into a selectable curve, then a tilt tone
# control and a dry/wet mix. The nonlinear stage runs at 2x the session rate.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(SATURATOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstSaturator
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstsaturator"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Satu
    DESCRIPTION       "General-purpose saturator with soft, tape and tube curves"
    CLAP_ID           "com.myaudiolab.myfirstsaturator"
    CLAP_FEATURES     audio-effect distortion saturation stereo
    SOURCES           ${SATURATOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstSaturatorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${SATURATOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
