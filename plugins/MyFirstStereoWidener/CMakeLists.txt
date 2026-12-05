# Stereo widener: mid/side width, bass mono, output trim and mix. Everything
# shared (formats, warning flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(STEREO_WIDENER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstStereoWidener
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirststereowidener"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfsw
    DESCRIPTION       "Stereo widener with bass mono, output trim and mix"
    CLAP_ID           "com.myaudiolab.myfirststereowidener"
    CLAP_FEATURES     audio-effect stereo
    SOURCES           ${STEREO_WIDENER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstStereoWidenerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${STEREO_WIDENER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
