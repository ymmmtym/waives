# Three-band transient shaper: a Linkwitz-Riley split whose bands are shaped
# independently. Everything shared lives in cmake/WaivesPlugin.cmake.

set(MULTIBAND_TRANSIENT_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMultibandTransientShaper
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmultibandtransientshaper"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfmt
    DESCRIPTION       "Three-band transient shaper with per-band attack and sustain"
    CLAP_ID           "com.myaudiolab.myfirstmultibandtransientshaper"
    CLAP_FEATURES     audio-effect dynamics stereo
    SOURCES           ${MULTIBAND_TRANSIENT_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMultibandTransientShaperTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MULTIBAND_TRANSIENT_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
