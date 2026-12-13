# Four-tap stereo delay: each tap has its own time, level and pan, and the
# summed taps feed a filtered feedback loop. The delay line and biquads come
# from shared/WaivesDsp.h; formats and the test harness live in
# cmake/WaivesPlugin.cmake.

set(MULTI_TAP_DELAY_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMultiTapDelay
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmultitapdelay"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfmt
    DESCRIPTION       "Four-tap stereo delay with per-tap time, level and pan"
    CLAP_ID           "com.myaudiolab.myfirstmultitapdelay"
    CLAP_FEATURES     audio-effect delay stereo
    SOURCES           ${MULTI_TAP_DELAY_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMultiTapDelayTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MULTI_TAP_DELAY_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
