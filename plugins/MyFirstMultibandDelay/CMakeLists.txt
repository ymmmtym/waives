# Three-band delay: Linkwitz-Riley crossovers split the input into low, mid and
# high bands, and each band has its own delay time, feedback and level. The
# delay lines and biquads come from shared/WaivesDsp.h; formats, warning flags
# and the test harness live in cmake/WaivesPlugin.cmake.

set(MULTIBAND_DELAY_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMultibandDelay
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmultibanddelay"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfmd
    DESCRIPTION       "Three-band delay with per-band time, feedback and level"
    CLAP_ID           "com.myaudiolab.myfirstmultibanddelay"
    CLAP_FEATURES     audio-effect delay stereo multiband
    SOURCES           ${MULTIBAND_DELAY_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMultibandDelayTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MULTIBAND_DELAY_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
