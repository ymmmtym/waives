# Guitar/bass speaker cabinet simulator: selectable cabinet voicings, a mic
# position that moves the top-end rolloff, and optional input drive.
# Everything shared (formats, warning flags, the test harness) lives in
# cmake/WaivesPlugin.cmake.

set(CABINET_SIM_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstCabinetSim
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirstcabinetsim"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Mfcb
    DESCRIPTION       "Speaker cabinet simulator with cabinet and mic position"
    CLAP_ID           "com.myaudiolab.myfirstcabinetsim"
    CLAP_FEATURES     audio-effect filter distortion stereo
    SOURCES           ${CABINET_SIM_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstCabinetSimTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${CABINET_SIM_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
