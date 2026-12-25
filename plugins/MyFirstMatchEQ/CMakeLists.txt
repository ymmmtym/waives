# Match EQ: learn a reference spectrum and a source spectrum, then apply the
# difference as a 16-band correction curve. Everything shared (formats, warning
# flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(MATCH_EQ_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMatchEQ
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmatcheq"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfmr
    DESCRIPTION       "Spectral match EQ: learn a reference and a source, apply the difference"
    CLAP_ID           "com.myaudiolab.myfirstmatcheq"
    CLAP_FEATURES     audio-effect filter equalizer stereo
    SOURCES           ${MATCH_EQ_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMatchEQTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MATCH_EQ_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
