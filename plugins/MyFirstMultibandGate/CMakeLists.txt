# Three-band gate: a Linkwitz-Riley split feeding one gate per band, with a
# solo for each band. Everything shared lives in cmake/WaivesPlugin.cmake.

set(MULTIBAND_GATE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMultibandGate
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmultibandgate"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfmg
    DESCRIPTION       "Three-band gate with Linkwitz-Riley splits and per-band listen"
    CLAP_ID           "com.myaudiolab.myfirstmultibandgate"
    CLAP_FEATURES     audio-effect gate multiband stereo
    SOURCES           ${MULTIBAND_GATE_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMultibandGateTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MULTIBAND_GATE_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
