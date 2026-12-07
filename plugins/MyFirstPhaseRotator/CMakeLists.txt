# All-pass phase rotator: rotates the phase around a corner frequency without
# touching the magnitude, so multi-mic sources can be aligned by ear.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(PHASE_ROTATOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstPhaseRotator
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstphaserotator"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfpr
    DESCRIPTION       "All-pass phase rotator for multi-mic alignment"
    CLAP_ID           "com.myaudiolab.myfirstphaserotator"
    CLAP_FEATURES     audio-effect filter stereo
    SOURCES           ${PHASE_ROTATOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstPhaseRotatorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${PHASE_ROTATOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
