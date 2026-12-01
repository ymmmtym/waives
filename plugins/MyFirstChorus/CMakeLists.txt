# Stereo chorus: one modulated delay tap per channel with quadrature LFOs.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(CHORUS_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstChorus
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstchorus"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfch
    DESCRIPTION       "Stereo chorus with quadrature LFOs and feedback"
    CLAP_ID           "com.myaudiolab.myfirstchorus"
    CLAP_FEATURES     audio-effect chorus stereo
    SOURCES           ${CHORUS_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstChorusTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${CHORUS_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
