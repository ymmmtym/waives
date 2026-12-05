# Stereo tremolo / auto-pan: a unipolar sine LFO on the gain, with a phase
# offset between left and right.

set(TREMOLO_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstTremolo
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirsttremolo"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mftr
    DESCRIPTION       "Stereo tremolo and auto-pan with phase offset"
    CLAP_ID           "com.myaudiolab.myfirsttremolo"
    CLAP_FEATURES     audio-effect modulation stereo
    SOURCES           ${TREMOLO_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstTremoloTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${TREMOLO_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
