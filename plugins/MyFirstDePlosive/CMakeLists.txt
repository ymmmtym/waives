# De-plosive: a 4th-order low band is subtracted from the input and ducked
# whenever its envelope crosses the threshold. Everything shared lives in
# cmake/WaivesPlugin.cmake.

set(DEPLOSIVE_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstDePlosive
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstdeplosive"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfdl
    DESCRIPTION       "De-plosive that ducks low-frequency bursts"
    CLAP_ID           "com.myaudiolab.myfirstdeplosive"
    CLAP_FEATURES     audio-effect filter dynamics
    SOURCES           ${DEPLOSIVE_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstDePlosiveTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${DEPLOSIVE_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
