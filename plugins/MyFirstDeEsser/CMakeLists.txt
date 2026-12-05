# Split-band de-esser: the band above SPLIT is compressed by its own detector,
# so sibilance comes down without dulling the rest of the signal.

set(DE_ESSER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstDeEsser
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstdeesser"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfde
    DESCRIPTION       "Split-band de-esser with range, listen and stereo-independent detection"
    CLAP_ID           "com.myaudiolab.myfirstdeesser"
    CLAP_FEATURES     audio-effect compressor de-esser stereo
    SOURCES           ${DE_ESSER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstDeEsserTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DE_ESSER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
