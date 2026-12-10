# Granular texture effect: a two-second ring per channel, read by a pool of
# Hann-windowed grains. Everything shared (formats, warning flags, the test
# harness) lives in cmake/WaivesPlugin.cmake.

set(GRANULAR_SOURCES
    Source/GranularEngine.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstGranular
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstgranular"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfgr
    DESCRIPTION       "Granular texture effect with pitch, density and stereo spread"
    CLAP_ID           "com.myaudiolab.myfirstgranular"
    CLAP_FEATURES     audio-effect granular delay pitch-shifter stereo
    SOURCES           ${GRANULAR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstGranularTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${GRANULAR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
