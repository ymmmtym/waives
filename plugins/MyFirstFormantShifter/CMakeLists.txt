# Formant shifter: an STFT whose magnitudes are re-mapped along the frequency
# axis while every bin keeps its original phase, so the pitch stays put and only
# the spectral envelope (the formants) moves.

set(FORMANT_SHIFTER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstFormantShifter
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstformantshifter"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfsh
    DESCRIPTION       "Pitch-preserving formant shifter (spectral envelope warp)"
    CLAP_ID           "com.myaudiolab.myfirstformantshifter"
    CLAP_FEATURES     audio-effect filter creative stereo
    SOURCES           ${FORMANT_SHIFTER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstFormantShifterTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${FORMANT_SHIFTER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
