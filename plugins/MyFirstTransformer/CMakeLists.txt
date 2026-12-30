# Transformer colouration: asymmetric core saturation, low-frequency core
# resonance and the leakage-inductance high roll-off of an output transformer.

set(TRANSFORMER_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

waives_add_plugin(MyFirstTransformer
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.myfirsttransformer"
    MANUFACTURER_CODE Myau
    PLUGIN_CODE       Tfrm
    DESCRIPTION       "Iron transformer colouration with core drive and weight"
    CLAP_ID           "com.myaudiolab.myfirsttransformer"
    CLAP_FEATURES     audio-effect distortion stereo
    SOURCES           ${TRANSFORMER_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MyFirstTransformerTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${TRANSFORMER_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
