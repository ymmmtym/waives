# Three-band linear-phase EQ: the shelf and bell magnitudes are applied to an
# overlap-add STFT, so the bands have zero phase shift.

set(LINEARPHASEEQ_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstLinearPhaseEQ
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstlineareq"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mlpe
    DESCRIPTION       "Three-band linear-phase EQ (low shelf / bell / high shelf)"
    CLAP_ID           "com.myaudiolab.myfirstlineareq"
    CLAP_FEATURES     audio-effect equalizer stereo
    SOURCES           ${LINEARPHASEEQ_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstLinearPhaseEQTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${LINEARPHASEEQ_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
