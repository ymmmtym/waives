# Equal-loudness volume control: a monitoring gain whose low and high shelves
# open up as the level drops, so the mix keeps its perceived balance quietly.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(LOUDNESS_CONTROL_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstLoudnessControl
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstloudnesscontrol"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mflc
    DESCRIPTION       "Equal-loudness monitoring volume with level-dependent low and high shelves"
    CLAP_ID           "com.myaudiolab.myfirstloudnesscontrol"
    CLAP_FEATURES     audio-effect equalizer gain stereo
    SOURCES           ${LOUDNESS_CONTROL_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstLoudnessControlTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${LOUDNESS_CONTROL_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
