# De-reverb: removes the reverberant tail from close-miked material.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(DEREVERB_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstDeReverb
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstdererverb"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfdr
    DESCRIPTION       "Removes the reverberant tail from a recording"
    CLAP_ID           "com.myaudiolab.myfirstdererverb"
    CLAP_FEATURES     audio-effect stereo restoration dynamics
    SOURCES           ${DEREVERB_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstDeReverbTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DEREVERB_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
