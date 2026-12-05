# Granular pitch shifter: two crossfaded delay taps per channel, +/- 12 semitones.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(PITCH_SHIFTER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstPitchShifter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstpitchshifter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfps
    DESCRIPTION       "Granular pitch shifter with +/- 12 semitones and mix"
    CLAP_ID           "com.myaudiolab.myfirstpitchshifter"
    CLAP_FEATURES     audio-effect pitch-shifter stereo
    SOURCES           ${PITCH_SHIFTER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstPitchShifterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${PITCH_SHIFTER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
