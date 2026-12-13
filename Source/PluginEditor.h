#pragma once
#include "PluginProcessor.h"
#include "Crayon.h"

/** the one big crayon knob: red progress arc, pointer, percentage in the middle, LESS / MORE underneath */
class BigKnob : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit BigKnob (juce::RangedAudioParameter&);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override { att.endGesture(); }
    void mouseDoubleClick (const juce::MouseEvent&) override { att.setValueAsCompleteGesture (defaultValue); }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    juce::RangedAudioParameter& param;
    float value = 50.0f, defaultValue = 50.0f, dragStart = 0.5f;
    juce::ParameterAttachment att;
};

class MIDClearEditor : public juce::AudioProcessorEditor
{
public:
    explicit MIDClearEditor (MIDClearProcessor&);
    ~MIDClearEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    BigKnob knob;
    juce::TooltipWindow tooltipWindow { this, 600 };
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MIDClearEditor)
};
