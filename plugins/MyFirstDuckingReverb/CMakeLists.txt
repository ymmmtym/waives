# A Schroeder reverb whose wet path follows an envelope of the dry input, so a
# loud phrase pushes the tail down and the gaps let it through. Everything
# shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(DUCKING_REVERB_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstDuckingReverb
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstduckingreverb"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfdr
    DESCRIPTION       "Reverb whose wet path is ducked by the dry input level"
    CLAP_ID           "com.myaudiolab.myfirstduckingreverb"
    CLAP_FEATURES     audio-effect reverb stereo
    SOURCES           ${DUCKING_REVERB_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils)

waives_add_plugin_tests(MyFirstDuckingReverbTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DUCKING_REVERB_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils)
