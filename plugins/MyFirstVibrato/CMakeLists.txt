# Vibrato: a single modulated delay tap per channel. Everything shared
# (formats, warning flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(VIBRATO_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstVibrato
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstvibrato"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfvb
    DESCRIPTION       "Vibrato with stereo LFO offset and a dry/wet mix"
    CLAP_ID           "com.myaudiolab.myfirstvibrato"
    CLAP_FEATURES     audio-effect modulation stereo
    SOURCES           ${VIBRATO_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstVibratoTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${VIBRATO_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
