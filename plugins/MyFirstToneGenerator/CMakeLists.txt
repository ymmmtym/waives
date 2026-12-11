# Signal generator: sine, white noise and pink noise with a blend control, for
# calibrating and testing a chain. Everything shared (formats, warning flags,
# the test harness) lives in cmake/WaivesPlugin.cmake.

set(TONE_GENERATOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstToneGenerator
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirsttonegenerator"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mtng
    DESCRIPTION       "Sine, white noise and pink noise generator with a blend control"
    CLAP_ID           "com.myaudiolab.myfirsttonegenerator"
    CLAP_FEATURES     audio-effect utility stereo
    SOURCES           ${TONE_GENERATOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstToneGeneratorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${TONE_GENERATOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
