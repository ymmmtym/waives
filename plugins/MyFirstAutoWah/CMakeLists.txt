# Envelope-controlled resonant band-pass: a wah that follows playing dynamics.
# Everything shared lives in cmake/WaivesPlugin.cmake.

set(AUTO_WAH_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstAutoWah
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstautowah"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfaw
    DESCRIPTION       "Envelope-controlled auto-wah with resonant band-pass, range and mix"
    CLAP_ID           "com.myaudiolab.myfirstautowah"
    CLAP_FEATURES     audio-effect filter modulation stereo
    SOURCES           ${AUTO_WAH_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstAutoWahTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${AUTO_WAH_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
