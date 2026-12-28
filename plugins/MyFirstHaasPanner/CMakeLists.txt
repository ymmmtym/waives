# Haas (precedence effect) panner: delays one channel by a few milliseconds so
# a mono source sits off-centre without a level change. Everything shared
# (formats, warning flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(HAAS_PANNER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstHaasPanner
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirsthaaspanner"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfhp
    DESCRIPTION       "Haas precedence-effect panner with dry blend"
    CLAP_ID           "com.myaudiolab.myfirsthaaspanner"
    CLAP_FEATURES     audio-effect stereo utility
    SOURCES           ${HAAS_PANNER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstHaasPannerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${HAAS_PANNER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
