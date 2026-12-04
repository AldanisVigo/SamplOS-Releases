// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

class MixerStrip final : public juce::Component {
    struct SliderStyle final : juce::LookAndFeel_V4 {
        void drawLinearSlider(juce::Graphics& g, int x, int y, int w, int h,
                              float position, float, float, juce::Slider::SliderStyle style,
                              juce::Slider&) override {
            if (style == juce::Slider::LinearVertical) {
                g.setColour(juce::Colour(0xffe0dfdf));
                g.fillRect(float(x + 3), position - 1.5f, float(w - 6), 3.f);
            } else {
                g.setColour(juce::Colour(0xff762838));
                g.fillRect(x, y + h / 2 - 2, w, 4);
                g.setColour(juce::Colour(0xfff4e9ec));
                g.fillRect(position - 3.f, float(y + 3), 6.f, float(h - 6));
            }
        }
    };

public:
    MixerStrip(studio::Engine::Channel& channel, juce::String name, juce::Colour colour)
        : state(channel), label(std::move(name)), tint(colour) {
        for (auto* slider : {&trim, &balance}) {
            slider->setLookAndFeel(&style);
            slider->setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
            slider->setPopupDisplayEnabled(true, false, this);
            addAndMakeVisible(*slider);
        }
        trim.setSliderStyle(juce::Slider::LinearVertical);
        trim.setRange(-60.0, 12.0, 0.1);
        trim.setSkewFactorFromMidPoint(0.0);
        trim.setValue(0.0);
        trim.setTextValueSuffix(" dB");
        trim.onValueChange = [this] {
            state.trim.store(float(std::pow(10.0, trim.getValue() / 20.0)));
            if (onTouched) onTouched();
        };
        trim.setTitle("Track gain trim");
        balance.setSliderStyle(juce::Slider::LinearHorizontal);
        balance.setRange(-1.0, 1.0, 0.01);
        balance.onValueChange = [this] { state.balance.store(float(balance.getValue())); if (onTouched) onTouched(); };
        balance.setTitle("Track stereo balance");
        for (auto* control : {&mute, &solo}) {
            control->setClickingTogglesState(true);
            control->setColour(juce::TextButton::buttonColourId, juce::Colour(0xff303944));
            control->setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff973148));
            addAndMakeVisible(*control);
        }
        mute.setToggleState(state.mute.load(), juce::dontSendNotification);
        solo.setToggleState(state.solo.load(), juce::dontSendNotification);
        mute.onClick = [this] { state.mute.store(mute.getToggleState()); if (onTouched) onTouched(); };
        solo.onClick = [this] { state.solo.store(solo.getToggleState()); if (onTouched) onTouched(); };
        syncControls();
    }

    std::function<void()> onTouched;

    void setChannelSelected(bool next) {
        if (selected != next) {
            selected = next;
            repaint();
        }
    }

    void syncControls() {
        trim.setValue(20.0 * std::log10(std::max(0.001f, state.trim.load())), juce::dontSendNotification);
        balance.setValue(state.balance.load(), juce::dontSendNotification);
        mute.setToggleState(state.mute.load(), juce::dontSendNotification);
        solo.setToggleState(state.solo.load(), juce::dontSendNotification);
        repaint();
    }

    ~MixerStrip() override {
        trim.setLookAndFeel(nullptr);
        balance.setLookAndFeel(nullptr);
    }

    void resized() override {
        auto area = getLocalBounds().reduced(10, 8);
        area.removeFromTop(28);
        auto buttons = area.removeFromBottom(26);
        mute.setBounds(buttons.removeFromLeft(buttons.getWidth() / 2).reduced(2, 0));
        solo.setBounds(buttons.reduced(2, 0));
        balance.setBounds(area.removeFromBottom(25).reduced(4, 2));
        trim.setBounds(area.reduced(3, 3));
    }

    void paint(juce::Graphics& g) override {
        g.setColour(selected ? juce::Colour(0xfff24e66) : tint.brighter(0.7f));
        g.setFont(juce::FontOptions(15.0f, juce::Font::bold));
        g.drawFittedText(label, getLocalBounds().withHeight(32).reduced(5, 1),
                         juce::Justification::centred, 1);
        const auto area = trim.getBounds().toFloat().reduced(7.f, 7.f);
        const auto barWidth = (area.getWidth() - 4.f) * 0.5f;
        drawMeter(g, area.withWidth(barWidth), state.peakLeft.load());
        drawMeter(g, area.withX(area.getRight() - barWidth).withWidth(barWidth), state.peakRight.load());
    }

private:
    static void drawMeter(juce::Graphics& g, juce::Rectangle<float> meter, float peak) {
        g.setColour(juce::Colour(0xff303239));
        g.fillRect(meter);
        const auto level = std::clamp((20.f * std::log10(std::max(0.001f, peak)) + 60.f) / 60.f, 0.f, 1.f);
        g.setColour(peak >= 1.f ? juce::Colour(0xffe62442) : juce::Colour(0xff72d9a1));
        g.fillRect(meter.removeFromBottom(meter.getHeight() * level));
    }

    studio::Engine::Channel& state;
    juce::String label;
    juce::Colour tint;
    bool selected = false;
    SliderStyle style;
    juce::Slider trim, balance;
    juce::TextButton mute{"M"}, solo{"S"};
};
