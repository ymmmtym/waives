# Antialiased triangle wavefolder: drive into a periodic fold, DC blocker,
# symmetry offset, output trim and dry/wet. Shared build settings (formats,
# warning flags, the test harness) live in cmake/WaivesPlugin.cmake.

set(WAVEFOLDER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstWavefolder
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstwavefolder"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfwf
    DESCRIPTION       "Antialiased triangle wavefolder with symmetry and mix"
    CLAP_ID           "com.myaudiolab.myfirstwavefolder"
    CLAP_FEATURES     audio-effect distortion stereo
    SOURCES           ${WAVEFOLDER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstWavefolderTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${WAVEFOLDER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
