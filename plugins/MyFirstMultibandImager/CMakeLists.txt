# Three-band stereo imager: independent mid/side width for the low, mid and
# high bands, with adjustable crossovers. Everything shared (formats, warning
# flags, the test harness) lives in cmake/WaivesPlugin.cmake.

set(MULTIBAND_IMAGER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstMultibandImager
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstmultibandimager"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfmi
    DESCRIPTION       "Three-band stereo imager with adjustable crossovers"
    CLAP_ID           "com.myaudiolab.myfirstmultibandimager"
    CLAP_FEATURES     audio-effect stereo
    SOURCES           ${MULTIBAND_IMAGER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstMultibandImagerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MULTIBAND_IMAGER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
