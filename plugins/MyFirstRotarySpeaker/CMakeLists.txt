# Rotary speaker: two-way rotor with amplitude modulation and Doppler shift.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(ROTARY_SPEAKER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstRotarySpeaker
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstrotaryspeaker"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfrs
    DESCRIPTION       "Rotary speaker with horn/drum rotors and Doppler shift"
    CLAP_ID           "com.myaudiolab.myfirstrotaryspeaker"
    CLAP_FEATURES     audio-effect modulation stereo
    SOURCES           ${ROTARY_SPEAKER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstRotarySpeakerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${ROTARY_SPEAKER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
