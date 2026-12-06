using juce::Colour;
using juce::Graphics;
using juce::Rectangle;
using juce::String;
const Colour ink{0xfff1f0fc}, quietText{0xffbcb4d8}, graphite{0xff0b0c1d};
const Colour mint{0xff69e2ff}, amber{0xfff1b989}, rule{0xff52436d}, deck{0xff17162f};
const Colour violet{0xffc499ff}, recordTint{0xfffa7399};

static juce::Font face(float size, bool bold = false)
{
    return juce::Font(juce::FontOptions(size, bold ? juce::Font::bold : juce::Font::plain));
}

static void textAt(Graphics& g, const String& text, Rectangle<int> box, float size,
                   Colour tint = ink, bool bold = false,
                   juce::Justification where = juce::Justification::centredLeft)
{
    g.setColour(tint);
    g.setFont(face(size, bold));
    g.drawFittedText(text, box, where, 1);
}

static void surface(Graphics& g, Rectangle<float> bounds)
{
    g.setGradientFill(juce::ColourGradient(Colour(0xff292141), bounds.getTopLeft(),
                                           deck, bounds.getBottomRight(), false));
    g.fillRoundedRectangle(bounds, 13);
    g.setColour(rule);
    g.drawRoundedRectangle(bounds.reduced(0.5f), 13, 1);
}

class PedalTile final : public juce::TextButton {
public:
    void configure(String title, String key, Colour colour)
    {
        setButtonText(title);
        binding = std::move(key);
        tone = colour;
    }

    void light(bool on)
    {
        if (signal == on) return;
        signal = on;
        repaint();
    }

    void paintButton(Graphics& g, bool hover, bool down) override
    {
        const auto bounds = getLocalBounds().toFloat().reduced(0.5f);
        const bool active = signal || down || getToggleState();
        g.setGradientFill(juce::ColourGradient(active ? tone.withAlpha(0.23f) : Colour(0xff342951),
                                               bounds.getTopLeft(), Colour(0xff1c1937),
                                               bounds.getBottomLeft(), false));
        g.fillRoundedRectangle(bounds, 9);
        g.setColour(active ? tone : hover ? Colour(0xff8b74b0) : rule);
        g.drawRoundedRectangle(bounds, 9, 1);
        g.setColour(active ? tone : Colour(0xff8874a6));
        g.fillEllipse(bounds.getX()+12, bounds.getY()+13, 6, 6);
        textAt(g, binding, getLocalBounds().withTrimmedLeft(25).withTrimmedRight(9).withHeight(29),
               11.5f, active ? tone : quietText, true);
        textAt(g, getButtonText(), getLocalBounds().withTrimmedLeft(11).withTrimmedRight(7).withTrimmedTop(24),
               getHeight() < 44 ? 13.0f : 15.0f, ink, true);
    }

private:
    String binding;
    Colour tone = mint;
    bool signal = false;
};

class StickPad final : public juce::Component {
public:
    StickPad(Processor& p, bool forLeftStick) : processor(p), left(forLeftStick)
    {
        setMouseCursor(juce::MouseCursor::CrosshairCursor);
    }

    void refresh(float a, float b)
    {
        if (a == x && b == y) return;
        x = a; y = b; repaint();
    }
    void mouseDown(const juce::MouseEvent& e) override { move(e.position, true); }
    void mouseDrag(const juce::MouseEvent& e) override { move(e.position, true); }
    void mouseUp(const juce::MouseEvent&) override
    {
        processor.setAxes(left, left ? x : 0.0f, 0.0f, false);
    }

    void paint(Graphics& g) override
    {
        auto bounds = getLocalBounds().toFloat().reduced(1);
        g.setColour(Colour(0xff11142d));
        g.fillRoundedRectangle(bounds, 8);
        g.setColour(rule);
        g.drawRoundedRectangle(bounds, 8, 1);
        const auto track = bounds.reduced(12, 10);
        for (int i=1; i<8; ++i) {
            const float point = track.getX() + track.getWidth() * i / 8.0f;
            g.setColour(i==4 ? Colour(0xff575487) : Colour(0xff2c2d50));
            g.drawVerticalLine(juce::roundToInt(point), track.getY(), track.getBottom());
        }
        for (int i=1; i<4; ++i) {
            const float point = track.getY() + track.getHeight() * i / 4.0f;
            g.setColour(i==2 ? Colour(0xff575487) : Colour(0xff2c2d50));
            g.drawHorizontalLine(juce::roundToInt(point), track.getX(), track.getRight());
        }
        const float xp=track.getCentreX() + x * track.getWidth() * 0.5f;
        const float yp=track.getCentreY() - y * track.getHeight() * 0.5f;
        g.setColour(Colour(0xff73669d).withAlpha(0.40f));
        g.drawEllipse(track.getCentreX()-30, track.getCentreY()-30, 60, 60, 1);
        g.drawEllipse(track.getCentreX()-42, track.getCentreY()-42, 84, 84, 0.65f);
        const Colour tint = left ? mint : amber;
        g.setColour(tint.withAlpha(0.15f));
        g.fillEllipse(xp-13, yp-13, 26, 26);
        g.setColour(tint);
        g.drawEllipse(xp-9, yp-9, 18, 18, 1);
        g.fillEllipse(xp-3, yp-3, 6, 6);
    }

private:
    void move(juce::Point<float> point, bool active)
    {
        const auto track = getLocalBounds().toFloat().reduced(13, 11);
        x = std::clamp(2.0f * (point.x - track.getCentreX()) / track.getWidth(), -1.0f, 1.0f);
        y = std::clamp(-2.0f * (point.y - track.getCentreY()) / track.getHeight(), -1.0f, 1.0f);
        processor.setAxes(left,x,y,active);
        repaint();
    }
    Processor& processor;
    bool left;
    float x = 0, y = 0;
};

class RhythmStrip final : public juce::Component {
public:
    explicit RhythmStrip(Processor& p) : processor(p) { setMouseCursor(juce::MouseCursor::PointingHandCursor); }
    void mouseDown(const juce::MouseEvent& event) override
    {
        if (!getLocalBounds().contains(event.getPosition())) return;
        processor.editRhythm(std::clamp(event.x * 16 / getWidth(), 0, 15));
        repaint();
    }

    void paint(Graphics& g) override
    {
        const auto pattern = processor.visibleRhythm();
        for (int i=0; i<16; ++i) {
            const float stepWidth = getWidth() / 16.0f;
            const auto cell = Rectangle<float>(i * stepWidth + 1.0f, 1.0f, stepWidth - 5.0f,
                                              static_cast<float>(getHeight()) - 3.0f);
            const bool active = (pattern & (1u << i)) != 0;
            g.setColour(active ? Colour(0xff393473) : i%4==0 ? Colour(0xff302a50) : Colour(0xff201b3a));
            g.fillRoundedRectangle(cell, 5);
            g.setColour(i == processor.step() ? amber : active ? mint : rule);
            g.drawRoundedRectangle(cell.reduced(0.5f),5,1);
            textAt(g, String(i+1), cell.getSmallestIntegerContainer(), 12, active ? mint : quietText,
                   active, juce::Justification::centred);
        }
    }
private:
    Processor& processor;
};

class Editor final : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit Editor(Processor& owner)
        : AudioProcessorEditor(owner), processor(owner), leftPad(owner,true), rightPad(owner,false),
          rhythm(owner), mixAttach(owner.state, "mix", mix), feedbackAttach(owner.state, "feedback", feedback)
    {
        setupTheme();
        addAndMakeVisible(arm);
        arm.onClick = [this] { bindFailed = !processor.arm(); repaint(); };
        constexpr std::array<const char*,8> titles{
            "Half Time","Grain Freeze","Slice Glide","Answer Back","Spectral Smear","Rhythm Imprint","Scene Morph","Bass Protect"};
        constexpr std::array<const char*,8> keys{
            "L2  HOLD","R2  HOLD","R1  +  RIGHT STICK","D-PAD UP","LEFT STICK UP","X  TAP","L3  TOGGLE","D-PAD DOWN"};
        for (size_t i=0; i<tiles.size(); ++i) {
            tiles[i].configure(titles[i], keys[i], i == 3 || i == 5 || i == 7 ? amber : mint);
            addAndMakeVisible(tiles[i]);
        }
        tiles[3].setClickingTogglesState(true);
        tiles[6].setClickingTogglesState(true);
        tiles[7].setClickingTogglesState(true);
        answerAttach = std::make_unique<ButtonAttachment>(owner.state, "answer", tiles[3]);
        sceneAttach = std::make_unique<ButtonAttachment>(owner.state, "scene", tiles[6]);
        bassAttach = std::make_unique<ButtonAttachment>(owner.state, "bass", tiles[7]);
        tiles[5].onClick = [this] { processor.registerTap(); };
        for (const auto i : {0u,1u,2u,4u}) tiles[i].onStateChange = [this] { updateManual(); };
        constexpr std::array<const char*,3> pedalTitles{"Chop","Phrase","Echo"};
        constexpr std::array<const char*,3> pedalKeys{"L1","R1","Y"};
        for (size_t i=0; i<pedals.size(); ++i) {
            pedals[i].configure(pedalTitles[i],pedalKeys[i],amber);
            pedals[i].onStateChange = [this] { updateManual(); };
            addAndMakeVisible(pedals[i]);
        }
        for (auto* slider : {&mix,&feedback}) {
            slider->setSliderStyle(juce::Slider::LinearHorizontal);
            slider->setTextBoxStyle(juce::Slider::TextBoxRight, false, 45, 22);
            slider->setNumDecimalPlacesToDisplay(2);
            addAndMakeVisible(*slider);
        }
        for (int i=0; i<ORBIT_BANK_COUNT; ++i) banks.addItem(orbit_bank_names[i],i+1);
        timing.addItem("On Press",1); timing.addItem("Beat Four",2);
        answerTime.addItem("1/8 note",1); answerTime.addItem("1/4 note",2);
        bankAttach = std::make_unique<ComboAttachment>(owner.state,"bank",banks);
        timingAttach = std::make_unique<ComboAttachment>(owner.state,"timing",timing);
        answerTimeAttach = std::make_unique<ComboAttachment>(owner.state,"answerDelay",answerTime);
        for (auto* combo : {&banks,&timing,&answerTime}) addAndMakeVisible(*combo);
        addAndMakeVisible(leftPad); addAndMakeVisible(rightPad); addAndMakeVisible(rhythm);
        clear.onClick = [this] { processor.clearRhythm(); };
        addAndMakeVisible(clear);
        addAndMakeVisible(recordTake);
        addAndMakeVisible(replayTake);
        recordTake.onClick = [this] { processor.toggleRecord(); repaint(); };
        replayTake.onClick = [this] { processor.toggleReplay(); repaint(); };
        for (int i=0; i<ORBIT_SCENE_COUNT; ++i) motionPreset.addItem(orbit_scene_names[i], i+1);
        motionPreset.onChange = [this] { processor.applyMotionPreset(motionPreset.getSelectedId() - 1); };
        for (int i=0; i<ORBIT_MOTION_COUNT; ++i) motionEffect.addItem(orbit_motion_names[i], i+1);
        constexpr std::array<const char*,3> shapes{"Sine", "Triangle", "Ramp"};
        constexpr std::array<const char*,5> rates{"1/8 note", "1/4 note", "1/2 note", "1 bar", "2 bars"};
        for (size_t i=0; i<shapes.size(); ++i)
            for (auto& combo : lfoShapes) combo.addItem(shapes[i], static_cast<int>(i+1));
        for (size_t i=0; i<rates.size(); ++i)
            for (auto& combo : lfoRates) combo.addItem(rates[i], static_cast<int>(i+1));
        cycle.addItem("1 bar", 1); cycle.addItem("2 bars", 2); cycle.addItem("4 bars", 3);
        const std::array<juce::ComboBox*,6> combos{&motionEffect,&cycle,&lfoShapes[0],&lfoRates[0],&lfoShapes[1],&lfoRates[1]};
        const std::array<const char*,6> comboIds{"motionEffect","autopilotBars","lfoShapeA","lfoRateA","lfoShapeB","lfoRateB"};
        for (size_t i=0; i<combos.size(); ++i) {
            addAndMakeVisible(*combos[i]);
            motionCombos[i] = std::make_unique<ComboAttachment>(owner.state, comboIds[i], *combos[i]);
        }
        const std::array<const char*,3> sliderIds{"motionWet","lfoDepthA","lfoDepthB"};
        for (size_t i=0; i<motionSliders.size(); ++i) {
            auto& slider = motionSliders[i];
            slider.setSliderStyle(juce::Slider::LinearHorizontal);
            slider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 46, 22);
            slider.setNumDecimalPlacesToDisplay(2);
            addAndMakeVisible(slider);
            motionSlidersAttach[i] = std::make_unique<SliderAttachment>(owner.state, sliderIds[i], slider);
        }
        addAndMakeVisible(motionPreset);
        addAndMakeVisible(autopilot);
        autopilot.onClick = [this] { processor.toggleAutopilot(); };
        const std::array<const char*,3> pages{"Performance","Effects","Legacy Motion"};
        for (size_t i=0;i<tabs.size();++i) {
            auto& tab = tabs[i];
            tab.setButtonText(pages[i]);
            tab.onClick = [this,i] { showPage(static_cast<int>(i)); };
            addAndMakeVisible(tab);
        }
        for (int i=0;i<=ORBIT_CHAIN_GLASS_MEMORY;++i)
            if (i != ORBIT_CHAIN_ROLL) chainPresets.addItem(orbit_chain_presets[i],i+1);
        chainPresets.addItem("Randomized",ORBIT_CHAIN_ROLL+1);
        chainPresets.onChange = [this] { processor.selectChain(chainPresets.getSelectedId()-1); };
        addAndMakeVisible(chainPresets);
        addAndMakeVisible(randomize);
        randomize.onClick = [this] { processor.rollChain(); };
        const std::array<const char*,3> slotIds{"chainSlotA","chainSlotB","chainSlotC"};
        for (size_t i=0;i<customSlots.size();++i) {
            auto& slot=customSlots[i];
            for (int e=0;e<CHAIN_EFFECT_COUNT;++e) slot.addItem(orbit_chain_effects[e],e+1);
            addAndMakeVisible(slot);
            chainSlots[i]=std::make_unique<ComboAttachment>(owner.state,slotIds[i],slot);
        }
        const std::array<const char*,3> memoryIds{"memorySensitivity","memorySize","memoryMix"};
        for (size_t i=0;i<memoryControls.size();++i) {
            auto& slider=memoryControls[i];
            slider.setSliderStyle(juce::Slider::LinearHorizontal);
            slider.setTextBoxStyle(juce::Slider::TextBoxRight,false,46,22);
            slider.setNumDecimalPlacesToDisplay(2);
            addAndMakeVisible(slider);
            memoryAttachments[i]=std::make_unique<SliderAttachment>(owner.state,memoryIds[i],slider);
        }
        setSize(984,768);
        showPage(0);
        timerCallback();
        startTimerHz(26);
    }

    ~Editor() override
    {
        stopTimer();
        for (auto& tile : tiles) tile.onStateChange = nullptr;
        for (auto& pedal : pedals) pedal.onStateChange = nullptr;
        processor.localButtons(0);
        processor.setAxes(false,0,0,false);
        setLookAndFeel(nullptr);
    }

    void resized() override
    {
        arm.setBounds(783,29,174,36);
        leftPad.setBounds(43,152,284,107);
        rightPad.setBounds(43,324,284,107);
        for (size_t i=0; i<tiles.size(); ++i)
            tiles[i].setBounds(375 + static_cast<int>(i%4)*148, 139+static_cast<int>(i/4)*76, 139, 65);
        for (size_t i=0; i<pedals.size(); ++i)
            pedals[i].setBounds(375+static_cast<int>(i)*107, 304, 99, 42);
        banks.setBounds(700,311,252,30);
        timing.setBounds(375,380,125,28);
        answerTime.setBounds(515,380,92,28);
        mix.setBounds(620,380,155,28);
        feedback.setBounds(790,380,161,28);
        clear.setBounds(855,487,102,28);
        rhythm.setBounds(43,529,914,45);
        recordTake.setBounds(653,651,133,32);
        replayTake.setBounds(808,651,132,32);
        for (size_t i=0;i<tabs.size();++i) tabs[i].setBounds(24+145*static_cast<int>(i),722,134,31);
        chainPresets.setBounds(43,157,272,36);
        randomize.setBounds(333,157,130,36);
        motionPreset.setBounds(43,163,219,29);
        motionEffect.setBounds(43,231,137,27);
        motionSliders[0].setBounds(190,231,107,27);
        autopilot.setBounds(736,163,137,29);
        cycle.setBounds(882,163,62,29);
        for (size_t i=0;i<customSlots.size();++i) {
            customSlots[i].setBounds(52+307*static_cast<int>(i),369,267,35);
            memoryControls[i].setBounds(47+306*static_cast<int>(i),465,270,31);
        }
        for (int i=0; i<2; ++i) {
            const int x = 330 + i * 306;
            lfoShapes[static_cast<size_t>(i)].setBounds(x,231,92,27);
            lfoRates[static_cast<size_t>(i)].setBounds(x+98,231,88,27);
            motionSliders[static_cast<size_t>(i+1)].setBounds(x+191,231,104,27);
        }
    }

    void paint(Graphics& g) override
    {
        const auto full = getLocalBounds().toFloat();
        juce::ColourGradient nebula(Colour(0xff3c2358), {280,-75}, graphite, full.getBottomRight(), false);
        nebula.addColour(0.42, Colour(0xff20233f));
        g.setGradientFill(nebula);
        g.fillRect(full);
        for (int i = 0; i < 111; ++i) {
            const float x = static_cast<float>((i * 307 + i * i * 13) % 984);
            const float y = static_cast<float>((i * 109 + i * i * 17) % 727);
            const float diameter = i % 7 == 0 ? 2.0f : 1.0f;
            g.setColour((i % 5 == 0 ? amber : mint).withAlpha(0.17f + (i%4) * 0.06f));
            g.fillEllipse(x,y,diameter,diameter);
        }
        g.saveState();
        g.reduceClipRegion(390,0,580,91);
        const auto orbitCentre = juce::Point<float>(735,11);
        for (int i = 0; i < 4; ++i) {
            const float radius = 94.0f + i * 31.0f;
            g.setColour(violet.withAlpha(0.23f - i * 0.04f));
            g.drawEllipse(orbitCentre.x-radius, orbitCentre.y-radius*0.34f, radius*2, radius*0.68f, 1);
        }
        g.restoreState();
        g.setColour(rule);
        g.drawHorizontalLine(91,22,962);
        textAt(g,"ORBIT BOARD", {24,18,366,47},35,ink,true);
        textAt(g,"AURAFRAME LABS", {27,66,250,16},11.5f,quietText,true);
        const bool connected = processor.remote().connected;
        const auto status = connected ? "Brick connected" : processor.armed() ? "Waiting for Brick" :
                            bindFailed ? "UDP 38322 unavailable" : "Controller idle";
        g.setColour(connected ? mint : amber);
        g.fillEllipse(493,35,7,7);
        textAt(g,status,{508,26,256,24},14,connected ? mint : quietText,true);
        textAt(g,"Pair code   "+String(processor.pairCode()),{508,52,250,19},13,quietText);
        if (page == 1) {
            paintEffects(g);
            return;
        }
        if (page == 2) {
        surface(g,{24,114,939,167});
        const auto motion = processor.motionDisplay();
        const bool motionOn = (motion >> 24 & ORBIT_STATUS_MOTION) != 0;
        textAt(g,"MOTION RACK",{43,126,207,28},15,ink,true);
        const auto lane = std::min(static_cast<unsigned>(ORBIT_MOTION_COUNT-1), motion & 7u);
        textAt(g,processor.selectedChain() != 0 ? "Chain active" : motionOn ? orbit_motion_names[lane] : "Standby",{300,163,150,28},13,motionOn ? mint : quietText,true);
        const auto phase = static_cast<float>((motion >> 8) & 255u) / 255.0f;
        const auto stereo = static_cast<float>((motion >> 16) & 255u) / 254.0f;
        g.setColour(rule);
        g.fillRoundedRectangle(457,174,246,3,1.5f);
        g.fillRoundedRectangle(457,185,246,3,1.5f);
        if (motionOn) {
            g.setColour(mint); g.fillEllipse(454 + phase * 246,171,8,8);
            g.setColour(amber); g.fillEllipse(454 + stereo * 246,182,8,8);
        }
        textAt(g,"Effect                        Wet",{43,200,253,25},13,quietText);
        textAt(g,"LFO A   /   Wet motion",{330,200,200,25},13,mint,true);
        textAt(g,"LFO B   /   Stereo motion",{636,200,208,25},13,amber,true);
            return;
        }
        surface(g,{24,106,323,349});
        surface(g,{361,106,602,349});
        surface(g,{24,473,939,131});
        surface(g,{24,616,939,90});
        textAt(g,"LEFT STICK", {43,118,282,25},14,mint,true);
        textAt(g,"X  Scene blend    /    Y  Spectral Smear", {43,262,287,26},12,quietText);
        textAt(g,"RIGHT STICK", {43,290,282,25},14,amber,true);
        textAt(g,"X  Scan or bend    /    Y  Spread or slew", {43,432,287,16},12,quietText);
        textAt(g,"LIVE EFFECTS", {375,112,390,23},13,quietText,true);
        textAt(g,"Phrase timing",{375,355,125,22},12,quietText);
        textAt(g,"Answer after",{515,355,114,22},12,quietText);
        textAt(g,"Effect mix",{626,355,124,22},12,quietText);
        textAt(g,"Echo feedback",{796,355,137,22},12,quietText);
        textAt(g,"Output",{375,416,61,23},12,quietText);
        g.setColour(Colour(0xff0e1720));
        g.fillRoundedRectangle(437,425,514,6,3);
        g.setColour(mint);
        g.fillRoundedRectangle(437,425,514 * shownLevel,6,3);
        textAt(g,"RHYTHM IMPRINT",{43,488,305,25},15,ink,true);
        textAt(g,"Tap X on the beat or click a step. Lit steps open the gate.",{235,488,607,25},13,quietText);
        textAt(g,"PERFORMANCE TAKE",{43,630,265,22},15,ink,true);
        const auto takeMode = processor.takeStatus();
        String takeText = "Record your controls against the FL timeline.";
        using Mode = orbit::PerformanceTake::Status;
        if (takeMode == Mode::armed) takeText = "Armed  /  Start FL Studio playback";
        else if (takeMode == Mode::recording) takeText = "Recording  /  Play the Brick";
        else if (processor.takeGestures() > 0) {
            if (takeMode == Mode::full) takeText = "Take limit reached  /  ";
            else takeText = processor.replayingNow() ? "Replaying  /  " : "Saved  /  ";
            takeText += String(processor.takeGestures())+" events   •   Beats "
                        +String(processor.takeStart()+1.0f,2)+" to "+String(processor.takeEnd()+1.0f,2);
        }
        const auto takeColour = processor.recordEnabled() ? recordTint : processor.replayingNow() ? mint : quietText;
        textAt(g,takeText,{43,656,585,28},13,takeColour,processor.recordEnabled());
    }

private:
    void showPage(int selected)
    {
        page=selected;
        for (size_t i=0;i<tabs.size();++i)
            tabs[i].setToggleState(static_cast<int>(i)==page,juce::dontSendNotification);
        for (auto& tile : tiles) tile.setVisible(page==0);
        for (auto& pedal : pedals) pedal.setVisible(page==0);
        for (auto* control : std::array<juce::Component*,11>{&leftPad,&rightPad,&rhythm,&clear,&recordTake,
                &replayTake,&banks,&timing,&answerTime,&mix,&feedback}) control->setVisible(page==0);
        chainPresets.setVisible(page==1);
        randomize.setVisible(page==1);
        const bool memorySelected=processor.selectedChain()%16>=ORBIT_CHAIN_MEMORY_SWELL;
        for (auto& slot : customSlots) slot.setVisible(page==1 && !memorySelected);
        for (auto& slider : memoryControls) slider.setVisible(page==1 && memorySelected);
        motionPreset.setVisible(page==2);
        motionEffect.setVisible(page==2);
        cycle.setVisible(page==2);
        for (auto& slider : motionSliders) slider.setVisible(page==2);
        for (auto& combo : lfoShapes) combo.setVisible(page==2);
        for (auto& combo : lfoRates) combo.setVisible(page==2);
        autopilot.setVisible(page!=0);
        autopilot.setBounds(page==1 ? 796 : 736,page==1 ? 157 : 163,137,page==1 ? 36 : 29);
        repaint();
    }

    void paintEffects(Graphics& g)
    {
        surface(g,{24,106,939,122});
        surface(g,{24,247,939,198});
        textAt(g,"EFFECTS",{43,121,300,24},17,ink,true);
        const auto status=processor.chainDisplay();
        const bool pending=(status & 128u)!=0;
        if (pending) textAt(g,"QUEUED FOR BAR LINE",{485,160,310,29},13,amber,true);
        const auto current=processor.selectedChain()%16;
        if (current>=ORBIT_CHAIN_MEMORY_SWELL) {
            const auto activity=processor.memoryDisplay();
            if (activity & (1u<<16)) textAt(g,"CAPTURING",{512,161,190,29},13,amber,true);
            const std::array<const char*,2> names{"Freeze","Glitch"};
            for (int i=0;i<2;++i) {
                const int x=52+460*i;
                const auto amount=static_cast<float>((activity>>(i*8))&255u)/255.0f;
                const auto tone=i==0 ? mint : violet;
                g.setColour(Colour(0xff141829));
                g.fillRoundedRectangle(static_cast<float>(x),278.0f,418.0f,124.0f,7.0f);
                textAt(g,names[static_cast<size_t>(i)],{x+17,296,300,33},22,tone,true);
                g.setColour(rule);
                g.fillRoundedRectangle(static_cast<float>(x+17),362.0f,384.0f,6.0f,3.0f);
                g.setColour(tone);
                g.fillRoundedRectangle(static_cast<float>(x+17),362.0f,384.0f*amount,6.0f,3.0f);
            }
            const std::array<const char*,3> labels{"Sensitivity","Capture size","Mix"};
            for (int i=0;i<3;++i) textAt(g,labels[static_cast<size_t>(i)],{48+306*i,438,256,27},14,quietText);
            return;
        }
        const bool custom=current==ORBIT_CHAIN_CUSTOM;
        for (int i=0;i<3;++i) {
            const int x=43+307*i;
            const auto id=std::min(static_cast<unsigned>(CHAIN_EFFECT_COUNT-1),(status >> ((i+1)*8)) & 255u);
            g.setColour(Colour(0xff17172e));
            g.fillRoundedRectangle(static_cast<float>(x),277.0f,286.0f,142.0f,9.0f);
            textAt(g, "Slot " + String(i+1),{x+12,291,255,26},13,quietText);
            textAt(g,orbit_chain_effects[id],{x+12,327,255,37},21,mint,true);
            if (i<2) textAt(g,"›",{x+289,323,18,35},19,violet,true);
        }
        if (custom) textAt(g,"Slot changes sync to the next bar during playback.",{43,462,862,27},14,quietText);
    }

    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    void setupTheme()
    {
        theme.setColour(juce::ComboBox::backgroundColourId, Colour(0xff211b3b));
        theme.setColour(juce::ComboBox::outlineColourId, rule);
        theme.setColour(juce::ComboBox::textColourId, ink);
        theme.setColour(juce::PopupMenu::backgroundColourId, deck);
        theme.setColour(juce::PopupMenu::textColourId, ink);
        theme.setColour(juce::PopupMenu::highlightedBackgroundColourId, Colour(0xff483774));
        theme.setColour(juce::TextButton::buttonColourId, Colour(0xff48356a));
        theme.setColour(juce::TextButton::textColourOffId, ink);
        theme.setColour(juce::Slider::trackColourId, mint);
        theme.setColour(juce::Slider::backgroundColourId, Colour(0xff423758));
        theme.setColour(juce::Slider::thumbColourId, ink);
        theme.setColour(juce::Slider::textBoxTextColourId, ink);
        theme.setColour(juce::Slider::textBoxOutlineColourId, rule);
        setLookAndFeel(&theme);
    }
    void updateManual()
    {
        int held = 0;
        for (size_t i=0; i<pedals.size(); ++i) if (pedals[i].isDown()) held |= 1<<i;
        if (tiles[0].isDown()) held |= ORBIT_HALF;
        if (tiles[1].isDown()) held |= ORBIT_FREEZE;
        if (tiles[2].isDown()) held |= localGlide;
        if (tiles[4].isDown()) held |= localSmear;
        processor.localButtons(held);
    }
    void timerCallback() override
    {
        const auto motion = processor.motionDisplay();
        autopilot.setButtonText((motion >> 24 & ORBIT_STATUS_AUTOPILOT) ? "Autopilot On" : "Autopilot Off");
        const auto selectedChain=processor.selectedChain()%16;
        chainPresets.setSelectedId(1+selectedChain,juce::dontSendNotification);
        const bool memorySelected=selectedChain>=ORBIT_CHAIN_MEMORY_SWELL;
        for (auto& slot : customSlots) {
            slot.setEnabled(selectedChain == ORBIT_CHAIN_CUSTOM);
            slot.setVisible(page==1 && !memorySelected);
        }
        for (auto& slider : memoryControls) slider.setVisible(page==1 && memorySelected);
        motionPreset.setSelectedId(1 + static_cast<int>(processor.state.getRawParameterValue("motionPreset")->load()),
                                   juce::dontSendNotification);
        const auto buttons = processor.buttonState();
        const auto axes = processor.displayAxes();
        for (size_t i=0; i<pedals.size(); ++i) pedals[i].light((buttons & (1<<i)) != 0);
        tiles[0].light((buttons & ORBIT_HALF) != 0);
        tiles[1].light((buttons & ORBIT_FREEZE) != 0);
        tiles[2].light((buttons & localGlide) != 0 ||
                       ((buttons & (ORBIT_PHRASE|ORBIT_FREEZE)) == ORBIT_PHRASE && std::abs(axes[2]) > 0.06f));
        tiles[4].light((buttons & localSmear) != 0 || axes[1] > 0.06f);
        tiles[3].light((processor.visibleOptions() & ORBIT_OPTION_ANSWER) != 0);
        tiles[5].light(processor.visibleRhythm() != 0);
        tiles[6].light((processor.visibleOptions() & ORBIT_OPTION_SCENE) != 0);
        tiles[7].light((processor.visibleOptions() & ORBIT_OPTION_BASS) != 0);
        recordTake.setButtonText(processor.recordEnabled() ? "Stop / Save" : "Record Take");
        recordTake.setColour(juce::TextButton::buttonColourId,
                             processor.recordEnabled() ? Colour(0xff843b60) : Colour(0xff55315f));
        replayTake.setEnabled(processor.takeGestures() > 0 && !processor.recordEnabled());
        replayTake.setButtonText(processor.replayEnabled() ? "Replay On" : "Replay Off");
        leftPad.refresh(axes[0],axes[1]);
        rightPad.refresh(axes[2],axes[3]);
        shownLevel = std::clamp(std::max(shownLevel * 0.82f, processor.level()), 0.0f, 1.0f);
        repaint();
    }

    Processor& processor;
    juce::LookAndFeel_V4 theme;
    juce::TextButton arm{"Arm this insert"}, clear{"Clear rhythm"};
    juce::TextButton recordTake{"Record Take"}, replayTake{"Replay Off"};
    std::array<PedalTile,8> tiles;
    std::array<PedalTile,3> pedals;
    StickPad leftPad, rightPad;
    RhythmStrip rhythm;
    juce::Slider mix, feedback;
    juce::AudioProcessorValueTreeState::SliderAttachment mixAttach, feedbackAttach;
    juce::ComboBox banks, timing, answerTime;
    std::unique_ptr<ButtonAttachment> answerAttach, sceneAttach, bassAttach;
    std::unique_ptr<ComboAttachment> bankAttach, timingAttach, answerTimeAttach;
    std::array<juce::TextButton,3> tabs;
    juce::ComboBox chainPresets;
    juce::TextButton randomize{"Randomize"};
    std::array<juce::ComboBox,3> customSlots;
    std::array<std::unique_ptr<ComboAttachment>,3> chainSlots;
    std::array<juce::Slider,3> memoryControls;
    std::array<std::unique_ptr<SliderAttachment>,3> memoryAttachments;
    int page=0;
    juce::TextButton autopilot{"Autopilot Off"};
    juce::ComboBox motionPreset, motionEffect, cycle;
    std::array<juce::ComboBox,2> lfoShapes, lfoRates;
    std::array<juce::Slider,3> motionSliders;
    std::array<std::unique_ptr<ComboAttachment>,6> motionCombos;
    std::array<std::unique_ptr<SliderAttachment>,3> motionSlidersAttach;
    bool bindFailed = false;
    float shownLevel = 0;
};
