# Tempo-synced volume envelope: one gain dip per cycle (duck, ramp or swell),
# locked to the host's bar position.

set(VOLUMESHAPER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstVolumeShaper
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstvolumeshaper"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfvs
    DESCRIPTION       "Tempo-synced volume envelope for pumping and ducking"
    CLAP_ID           "com.myaudiolab.myfirstvolumeshaper"
    CLAP_FEATURES     audio-effect utility dynamics
    SOURCES           ${VOLUMESHAPER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstVolumeShaperTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${VOLUMESHAPER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
