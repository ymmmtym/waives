# Harmonic tremolo: the input is split into low and high bands, then the two
# bands are modulated in opposite phase.

set(HARMONIC_TREMOLO_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstHarmonicTremolo
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstharmonictremolo"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfht
    DESCRIPTION       "Harmonic tremolo with opposite-phase low and high bands"
    CLAP_ID           "com.myaudiolab.myfirstharmonictremolo"
    CLAP_FEATURES     audio-effect modulation stereo
    SOURCES           ${HARMONIC_TREMOLO_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstHarmonicTremoloTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${HARMONIC_TREMOLO_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
