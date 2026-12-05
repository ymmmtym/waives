# Ring modulator: carrier sine multiplied with the input, stereo spread, mix
# and output trim. Everything shared (formats, warning flags, the test harness)
# lives in cmake/WaivesPlugin.cmake.

set(RING_MODULATOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstRingModulator
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstringmodulator"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfrm
    DESCRIPTION       "Ring modulator with stereo spread, mix and output trim"
    CLAP_ID           "com.myaudiolab.myfirstringmodulator"
    CLAP_FEATURES     audio-effect modulation stereo
    SOURCES           ${RING_MODULATOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstRingModulatorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${RING_MODULATOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
