# Tuned resonator bank: three feedback combs at the fundamental and its second
# and third harmonics turn short transients into a pitched ring. Shared formats,
# warning flags and the test harness live in cmake/WaivesPlugin.cmake.

set(RESONATOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstResonator
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstresonator"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfrn
    DESCRIPTION       "Tuned resonator bank: adds pitched resonance to transients"
    CLAP_ID           "com.myaudiolab.myfirstresonator"
    CLAP_FEATURES     audio-effect filter stereo
    SOURCES           ${RESONATOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstResonatorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${RESONATOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
