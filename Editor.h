const Colour panel(0xff162324), ink(0xfff5e9cf), muted(0xffa4b9b2), amber(0xffffa455);
struct Face : LookAndFeel_V4 {
    void drawButtonBackground(Graphics &g, Button &b, const Colour &, bool over, bool down) override {
        auto r = b.getLocalBounds().toFloat().reduced(.5f);
        g.setColour(b.getToggleState() ? amber : panel.brighter(down ? .18f : over ? .12f : .05f));
        g.fillRoundedRectangle(r, 5);
        g.setColour(b.hasKeyboardFocus(false) ? ink : muted.withAlpha(.25f));
        g.drawRoundedRectangle(r, 5, 1);
    }
    Font getTextButtonFont(TextButton &, int) override { return Font(FontOptions(16, Font::bold)); }
    void drawRotarySlider(Graphics &g, int x, int y, int width, int height, float pos, float start, float end,
                          Slider &s) override {
        auto centre = Point<float>(x + width * .5f, y + height * .5f);
        float r = jmin(width, height) * .5f - 7, angle = start + pos * (end - start);
        auto point = [&](float a, float dist) { return centre.getPointOnCircumference(dist, a); };
        auto arc = [&](float a, float b, Colour colour) {
            Path path;
            path.addCentredArc(centre.x, centre.y, r, r, 0, a, b, true);
            g.setColour(colour);
            g.strokePath(path, PathStrokeType(3.5f, PathStrokeType::curved, PathStrokeType::rounded));
        };
        arc(start, end, Colour(0xff405051));
        float zero = start + (float)s.valueToProportionOfLength(0) * (end - start);
        arc(jmin(zero, angle), jmax(zero, angle), amber);
        for (int i = 0; i <= 24; ++i) {
            float a = start + i * (end - start) / 24;
            g.setColour(i % 6 ? muted.withAlpha(.5f) : ink);
            g.drawLine({point(a, r + 4), point(a, r + (i % 6 ? 6 : 9))}, 1);
        }
        auto disc = Rectangle<float>().withSizeKeepingCentre(2 * r - 13, 2 * r - 13).withCentre(centre);
        g.setColour(Colours::black.withAlpha(.45f));
        g.fillEllipse(disc.translated(0, 3).expanded(2));
        g.setGradientFill(ColourGradient(Colour(0xff657574), centre.x, disc.getY(), Colour(0xff283435),
                                         centre.x, disc.getBottom(), false));
        g.fillEllipse(disc);
        g.setColour(s.isMouseOverOrDragging() || s.hasKeyboardFocus(true) ? amber : ink);
        g.drawLine({point(angle, r * .39f), point(angle, r - 10)}, 3.5f);
    }
};

class Editor final : public AudioProcessorEditor, private Timer {
  public:
    explicit Editor(Processor &processor)
        : AudioProcessorEditor(processor), proc(processor),
          selection(*proc.state.getParameter("style"), [this](float v) {
              for (int i = 0; i < 6; ++i)
                  buttons[i].setToggleState(i == roundToInt(v), dontSendNotification);
              repaint();
          }) {
        setLookAndFeel(&face);
        setOpaque(true);
        for (int i = 0; i < 6; ++i) {
            auto &button = buttons[i];
            button.setButtonText(styles[i]);
            button.onClick = [this, i] { selection.setValueAsCompleteGesture((float)i); };
            configure(button);
            auto &dial = dials[i];
            auto c = controls[i];
            dial.setName(c.name);
            dial.setTitle(c.name);
            dial.setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
            dial.setTextBoxStyle(Slider::TextBoxBelow, false, 95, 24);
            dial.setColour(Slider::textBoxOutlineColourId, Colours::transparentBlack);
            dial.setColour(Slider::textBoxTextColourId, ink);
            dial.setColour(Slider::textBoxBackgroundColourId, panel);
            addAndMakeVisible(dial);
            links[i] = std::make_unique<Tree::SliderAttachment>(proc.state, c.id, dial);
            dial.textFromValueFunction = [c](double v) { return String(v, 1) + c.unit; };
            dial.updateText();
            dial.setDoubleClickReturnValue(true, c.initial);
        }
        selection.sendInitialUpdate();
        bypass.setButtonText("Bypass");
        bypass.setClickingTogglesState(true);
        configure(bypass);
        bypassLink = std::make_unique<Tree::ButtonAttachment>(proc.state, "bypass", bypass);
        setSize(820, 372);
        startTimerHz(30);
    }
    ~Editor() override {
        stopTimer();
        setLookAndFeel(nullptr);
    }

    void resized() override {
        bypass.setBounds(690, 27, 98, 33);
        for (int i = 0; i < 6; ++i) {
            buttons[i].setBounds(32 + i * 127, 93, 121, 37);
            dials[i].setBounds(33 + i * 127, 177, 119, 138);
        }
    }

    void paint(Graphics &g) override {
        g.fillAll(panel);
        g.setColour(amber);
        g.fillEllipse(57, 21, 24, 24);
        Path peaks;
        peaks.startNewSubPath(32, 61);
        peaks.lineTo(53, 31);
        peaks.lineTo(67, 50);
        peaks.lineTo(79, 37);
        peaks.lineTo(96, 61);
        peaks.closeSubPath();
        g.setColour(panel);
        g.fillPath(peaks);
        g.setColour(ink);
        g.strokePath(peaks, PathStrokeType(2, PathStrokeType::curved));
        g.setFont(FontOptions(31, Font::bold));
        g.drawText("Wanderer", 111, 17, 210, 35, Justification::centredLeft);
        g.setColour(amber);
        g.setFont(FontOptions(12, Font::bold).withKerningFactor(.24f));
        g.drawText("SATURATION", 113, 50, 175, 16, Justification::centredLeft);
        for (int row = 0; row < 2; ++row) {
            int y = 30 + row * 21;
            g.setColour(muted);
            g.setFont(FontOptions(12, Font::bold));
            g.drawText(row ? "OUT" : "IN", 297, y - 4, 38, 16, Justification::centredRight);
            for (int j = 0; j < 39; ++j) {
                Colour col = j >= 36 ? Colour(0xffff6956) : j >= 30 ? amber : Colour(0xff80d2b7);
                g.setColour(levels[row] > j - 36 ? col : col.withAlpha(.15f));
                g.fillRect(346 + j * 7, y, 5, 8);
            }
            g.setColour(levels[row] >= 0 ? Colour(0xffff6956) : ink);
            g.drawText(levels[row] <= -60 ? String("-inf") : String(levels[row], 1), 618, y - 5, 43, 18,
                       Justification::centredRight);
        }
        g.setColour(Colour(0xff364645));
        g.fillRect(32, 145, 756, 1);
        g.fillRect(32, 328, 756, 1);
        for (int i = 0; i < 6; ++i) {
            g.setFont(FontOptions(14, Font::bold).withKerningFactor(.09f));
            g.setColour(ink);
            g.drawText(String(controls[i].name).toUpperCase(), 32 + i * 127, 155, 121, 22,
                       Justification::centred);
        }
        g.setColour(muted);
        g.setFont(FontOptions(14));
        const char *hints[]{"Dynamic bias with a stronger saturation blend",
                            "Lighter drive with a softer high shelf",
                            "Smooth, symmetrical compression",
                            "Asymmetric breakup for even harmonics",
                            "Flat peaks and a sharp edge",
                            "Wave folding for complex overtones"};
        for (int i = 0; i < 6; ++i)
            if (buttons[i].getToggleState())
                g.drawText(hints[i], 32, 337, 570, 24, Justification::centredLeft);
        g.drawText("2x OVERSAMPLING", 600, 337, 188, 24, Justification::centredRight);
    }

  private:
    void configure(TextButton &button) {
        button.setColour(TextButton::textColourOffId, ink);
        button.setColour(TextButton::textColourOnId, panel);
        addAndMakeVisible(button);
    }
    void timerCallback() override {
        bool changed = false;
        for (int i = 0; i < 2; ++i) {
            float next = jmax(levels[i] - .7f, Decibels::gainToDecibels(proc.peaks[i].exchange(0.f), -60.f));
            changed |= next != levels[i];
            levels[i] = next;
        }
        if (changed)
            repaint(290, 20, 380, 54);
    }
    Processor &proc;
    Face face;
    TextButton buttons[6], bypass;
    Slider dials[6];
    ParameterAttachment selection;
    std::unique_ptr<Tree::SliderAttachment> links[6];
    std::unique_ptr<Tree::ButtonAttachment> bypassLink;
    float levels[2]{-60, -60};
};
AudioProcessorEditor *Processor::createEditor() {
    return new Editor(*this);
}
