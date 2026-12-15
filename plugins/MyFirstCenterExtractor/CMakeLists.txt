# Centre extractor: removes the correlated centre component above a
# selectable bass frequency, keeping the low end intact. Everything shared
# (formats, warning flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(CENTER_EXTRACTOR_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstCenterExtractor
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstcenterextractor"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfce
    DESCRIPTION       "Bass-preserving centre extractor and vocal remover"
    CLAP_ID           "com.myaudiolab.myfirstcenterextractor"
    CLAP_FEATURES     audio-effect stereo utility
    SOURCES           ${CENTER_EXTRACTOR_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstCenterExtractorTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${CENTER_EXTRACTOR_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
