# Asymmetric silicon fuzz: fixed rails, a drive stage in front of them and a
# tone low-pass after. Everything shared (formats, warning flags, the test
# harness) lives in cmake/WaivesPlugin.cmake.

set(FUZZ_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstFuzz
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstfuzz"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mffz
    DESCRIPTION       "Asymmetric silicon fuzz with drive, tone and level"
    CLAP_ID           "com.myaudiolab.myfirstfuzz"
    CLAP_FEATURES     audio-effect distortion stereo
    SOURCES           ${FUZZ_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstFuzzTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${FUZZ_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
