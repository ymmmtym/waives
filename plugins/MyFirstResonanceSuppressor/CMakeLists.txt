# Automatic resonance suppressor: a fixed band-pass detector bank drives one
# bell cut per band. Everything shared (formats, warning flags, the test
# harness) lives in cmake/WaivesPlugin.cmake.

set(RESONANCE_SUPPRESSOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstResonanceSuppressor
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstresonancesuppressor"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfrz
    DESCRIPTION       "Automatic resonance suppressor with a 10-band detector bank"
    CLAP_ID           "com.myaudiolab.myfirstresonancesuppressor"
    CLAP_FEATURES     audio-effect filter eq stereo
    SOURCES           ${RESONANCE_SUPPRESSOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstResonanceSuppressorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${RESONANCE_SUPPRESSOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
