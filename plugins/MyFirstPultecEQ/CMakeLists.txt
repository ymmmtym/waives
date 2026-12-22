# Passive-style EQ: a low boost and a low attenuation that share a corner
# frequency, a high boost with a bandwidth control, and a high attenuation.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(PULTEC_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstPultecEQ
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstpulteceq"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfpe
    DESCRIPTION       "Passive-style EQ with low boost/attenuate and high bandwidth"
    CLAP_ID           "com.myaudiolab.myfirstpulteceq"
    CLAP_FEATURES     audio-effect equalizer stereo
    SOURCES           ${PULTEC_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstPultecEQTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${PULTEC_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
