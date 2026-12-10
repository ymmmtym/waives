# Spring reverb: four dispersive delay loops (two per side) with damping, a
# drive stage and a mid/side width control. Everything shared lives in
# cmake/WaivesPlugin.cmake.

set(SPRING_REVERB_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstSpringReverb
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstspringreverb"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfsg
    DESCRIPTION       "Dispersive spring reverb with drive and stereo width"
    CLAP_ID           "com.myaudiolab.myfirstspringreverb"
    CLAP_FEATURES     audio-effect reverb stereo
    SOURCES           ${SPRING_REVERB_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstSpringReverbTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${SPRING_REVERB_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
