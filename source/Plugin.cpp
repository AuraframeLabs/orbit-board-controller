#include <juce_audio_processors/juce_audio_processors.h>
#include "PerformanceRack.h"
#include "PerformanceTake.h"
#include "ChainRack.h"
#include "LoopFlip.h"
#include "ImpulseMemory.h"
#include "Link.h"

namespace {
constexpr int localGlide = 32, localSmear = 64;

static juce::String encodeTake(const orbit::TakeData& data)
{
    if (data.empty()) return {};
    juce::MemoryOutputStream bytes;
    bytes.writeInt(0x4f425431);
    bytes.writeInt(static_cast<int>(data.events.size()));
    bytes.writeDouble(data.start);
    bytes.writeDouble(data.end);
    for (const auto& event : data.events) {
        bytes.writeDouble(event.beat);
        for (float axis : event.controls.axes) bytes.writeFloat(axis);
        bytes.writeShort(static_cast<short>(event.controls.rhythm));
        bytes.writeByte(static_cast<char>(event.controls.buttons));
        bytes.writeByte(static_cast<char>(event.controls.options));
        bytes.writeByte(static_cast<char>(event.controls.bank));
        bytes.writeByte(static_cast<char>(event.controls.timing));
        bytes.writeByte(static_cast<char>(event.controls.answerDelay));
    }
    return bytes.getMemoryBlock().toBase64Encoding();
}

static orbit::TakeData decodeTake(const juce::String& encoded)
{
    if (encoded.isEmpty() || encoded.length() > 1000000) return {};
    juce::MemoryBlock bytes;
    if (!bytes.fromBase64Encoding(encoded)) return {};
    juce::MemoryInputStream input(bytes, false);
    if (input.readInt() != 0x4f425431) return {};
    const int count = input.readInt();
    if (count <= 0 || static_cast<size_t>(count) > orbit::PerformanceTake::limit ||
        bytes.getSize() != 24u + static_cast<size_t>(count) * 31u) return {};
    orbit::TakeData take;
    take.start = input.readDouble();
    take.end = input.readDouble();
    if (!std::isfinite(take.start) || !std::isfinite(take.end) || take.end <= take.start) return {};
    take.events.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        orbit::TakeEvent event;
        event.beat = input.readDouble();
        if (!std::isfinite(event.beat) || event.beat < take.start || event.beat >= take.end ||
            (i == 0 && event.beat != take.start) || (!take.events.empty() && event.beat <= take.events.back().beat))
            return {};
        for (auto& axis : event.controls.axes) {
            axis = input.readFloat();
            if (!std::isfinite(axis) || axis < -1.0f || axis > 1.0f) return {};
        }
        event.controls.rhythm = static_cast<uint16_t>(input.readShort());
        event.controls.buttons = static_cast<uint8_t>(input.readByte());
        event.controls.options = static_cast<uint8_t>(input.readByte());
        event.controls.bank = static_cast<uint8_t>(input.readByte());
        event.controls.timing = static_cast<uint8_t>(input.readByte());
        event.controls.answerDelay = static_cast<uint8_t>(input.readByte());
        if (event.controls.buttons > 127 || event.controls.options > 7 ||
            event.controls.bank >= ORBIT_BANK_COUNT || event.controls.timing > 1 ||
            event.controls.answerDelay > 1) return {};
        take.events.push_back(event);
    }
    return take;
}
std::atomic<uint32_t> nextInstance{1};

class Processor final : public juce::AudioProcessor, private juce::Timer {
public:
    Processor()
        : AudioProcessor(BusesProperties().withInput("Input", juce::AudioChannelSet::stereo(), true)
                                          .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
          state(*this, nullptr, "OrbitBoard", parameters())
    {
        startTimer(10);
    }

    ~Processor() override { stopTimer(); link->disarm(instance); }
    const juce::String getName() const override { return "Orbit Board FX"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 12; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    bool isBusesLayoutSupported(const BusesLayout& sizes) const override
    {
        const auto out = sizes.getMainOutputChannelSet();
        return out == sizes.getMainInputChannelSet()
            && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
    }

    void prepareToPlay(double rate, int) override
    {
        sampleRate = std::max(8000.0, rate);
        engine.prepare(rate);
        rack.prepare(rate);
        motion.prepare(rate);
        chain.prepare(rate);
        memory.prepare(rate);
        reset();
    }
    void releaseResources() override {}
    void reset() override
    {
        engine.reset(); rack.reset(); motion.reset(); chain.reset(); memory.reset(); pendingTap.store(false);
        hadTimelineClock = false;
        uiReplaying.store(false);
        uiAutoFlip.store(false);
    }

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals quiet;
        if (buffer.getNumChannels() == 0 || buffer.getNumSamples() == 0) return;
        double bpm = 120.0, beat = 0;
        bool playing = false, hasBeat = false;
        if (auto* playHead = getPlayHead()) {
            if (auto position = playHead->getPosition()) {
                bpm = position->getBpm().orFallback(120.0);
                playing = position->getIsPlaying();
                const auto ppq = position->getPpqPosition();
                hasBeat = ppq.hasValue();
                beat = ppq.orFallback(0.0);
            }
        }

        const bool realtime = !isNonRealtime();
        const auto remote = realtime ? link->live(instance) : OrbitLink::Live{};
        const int buttons = remote.buttons | (realtime ? manual.load(std::memory_order_relaxed) : 0);
        const bool useRight = rightActive.load(std::memory_order_relaxed) && realtime;
        const bool useLeft = leftActive.load(std::memory_order_relaxed) && realtime;
        orbit::TakeControls live;
        live.buttons = static_cast<uint8_t>(buttons);
        live.options = optionFlags();
        live.bank = static_cast<uint8_t>(bankIndex());
        live.timing = timingParameter->load(std::memory_order_relaxed) > 0.5f;
        live.answerDelay = answerDelay->load(std::memory_order_relaxed) > 0.5f;
        live.axes[ORBIT_LX] = useLeft ? leftMouseX.load(std::memory_order_relaxed) :
                             remote.connected ? remote.axes[ORBIT_LX] : scenePosition->load(std::memory_order_relaxed);
        live.axes[ORBIT_LY] = useLeft ? leftMouseY.load(std::memory_order_relaxed) : remote.axes[ORBIT_LY];
        live.axes[ORBIT_RX] = useRight ? mouseX.load(std::memory_order_relaxed) : remote.axes[ORBIT_RX];
        live.axes[ORBIT_RY] = useRight ? mouseY.load(std::memory_order_relaxed) : remote.axes[ORBIT_RY];

        const double goodBpm = std::isfinite(bpm) && bpm > 0.0 ? bpm : 120.0;
        const bool clock = playing && hasBeat && std::isfinite(beat);
        const auto beatPerFrame = goodBpm / (60.0 * sampleRate);
        const auto frames = buffer.getNumSamples();
        live.rhythm = rhythmPattern();
        if (realtime && pendingTap.exchange(false, std::memory_order_relaxed)
            && (!take.replayEnabled() || take.recordEnabled() || !clock)) {
            rack.beginBlock(goodBpm, playing, hasBeat, beat, makeRack(live));
            const auto bit = static_cast<uint16_t>(1u << rack.tapStep());
            live.rhythm = static_cast<uint16_t>(rhythm.fetch_or(bit, std::memory_order_relaxed) | bit);
        }
        take.process(beat, beatPerFrame, frames, clock, realtime, live);

        const bool replaying = take.shouldReplay();
        if (clock && hadTimelineClock &&
            std::abs(beat - priorTimelineEnd) > std::max(1.0e-7, beatPerFrame * 3.0)) {
            motion.resync();
            chain.reposition(beat);
            memory.reset();
            if (replaying) { engine.reset(); rack.reset(); }
        }
        hadTimelineClock = clock;
        priorTimelineEnd = clock ? beat + frames * beatPerFrame : 0.0;

        auto* left = buffer.getWritePointer(0);
        auto* right = buffer.getNumChannels() > 1 ? buffer.getWritePointer(1) : nullptr;
        const float feedback = feedbackParameter->load(std::memory_order_relaxed);
        orbit::MotionSettings motionSettings;
        motionSettings.effect = static_cast<int>(readMotion(effectParameter));
        motionSettings.shapeA = static_cast<int>(readMotion(shapeAParameter));
        motionSettings.shapeB = static_cast<int>(readMotion(shapeBParameter));
        motionSettings.rateA = static_cast<int>(readMotion(rateAParameter));
        motionSettings.rateB = static_cast<int>(readMotion(rateBParameter));
        motionSettings.cycleBars = 1 << static_cast<int>(readMotion(barsParameter));
        motionSettings.wet = readMotion(wetParameter);
        motionSettings.depthA = readMotion(depthAParameter);
        motionSettings.depthB = readMotion(depthBParameter);
        motionSettings.autopilot = readMotion(autopilotParameter) > .5f;
        const int patch = selectedChain();
        const int seed = patch / 16;
        const int chainPreset = patch % 16;
        const std::array<int,3> customChain{
            static_cast<int>(readMotion(chainSlotA)), static_cast<int>(readMotion(chainSlotB)),
            static_cast<int>(readMotion(chainSlotC))};
        motionSettings.wet = chainPreset == 0 ? motionSettings.wet : 0.0f;
        motion.begin(goodBpm, clock, beat, motionSettings);
        const bool memoryActive=chainPreset >= ORBIT_CHAIN_MEMORY_SWELL;
        const int audioChain=memoryActive ? (chainPreset == ORBIT_CHAIN_GLASS_MEMORY ? 5 : 0) : chainPreset;
        chain.begin(goodBpm,clock,beat,audioChain,seed,motionSettings.autopilot,customChain);
        const auto reaction=orbit::impulseSettings(chainPreset,readMotion(memorySensitivity),
            readMotion(memorySize),readMotion(memoryMix),motionSettings.autopilot);
        memory.begin(goodBpm,clock,beat,reaction);
        float maxLevel = 0;
        int offset = 0;
        orbit::TakeControls last = live;
        const bool autoFlip = chainPreset == ORBIT_CHAIN_LOOP_FLIP && motionSettings.autopilot && clock;
        uiAutoFlip.store(autoFlip,std::memory_order_relaxed);
        while (offset < frames) {
            const double at = clock ? beat + offset * beatPerFrame : beat;
            const auto section = replaying ? take.section(at) : orbit::PerformanceTake::Section{live};
            auto controls = section.controls;
            int count = frames - offset;
            if (replaying && std::isfinite(section.nextBeat)) {
                const auto until = (section.nextBeat - at) / beatPerFrame;
                if (until < count) count = std::max(1, static_cast<int>(std::ceil(until - 1.0e-8)));
            }
            auto settings = makeRack(controls);
            if (autoFlip && controls.buttons == 0) {
                const auto nextStep = (std::floor(at * 4.0 + 1.0e-8) + 1.0) * .25;
                const auto samplesUntil = (nextStep - at) / beatPerFrame;
                if (samplesUntil < count)
                    count = std::max(1,static_cast<int>(std::ceil(samplesUntil - 1.0e-8)));
                const auto automatic = orbit::loopFlipAt(at);
                const auto manualSettings = settings;
                settings = automatic.rack;
                settings.depth = manualSettings.depth;
                settings.bass = manualSettings.bass;
                if (manualSettings.rhythm) settings.rhythm = manualSettings.rhythm;
                controls.buttons = static_cast<uint8_t>(automatic.buttons);
                controls.bank = static_cast<uint8_t>(automatic.bank);
                controls.timing = 0;
                controls.options = static_cast<uint8_t>((settings.answer ? ORBIT_OPTION_ANSWER : 0)
                    | (settings.bass ? ORBIT_OPTION_BASS : 0));
                controls.rhythm = settings.rhythm;
                controls.axes[ORBIT_RX] = settings.scan;
                controls.axes[ORBIT_RY] = settings.spread;
                controls.axes[ORBIT_LY] = settings.smear;
            }
            const int effective = controls.buttons | ((controls.buttons & localGlide) != 0 ? ORBIT_PHRASE : 0);
            engine.beginBlock(goodBpm, playing, hasBeat, at, effective & ORBIT_BUTTONS, settings.depth,
                              feedback, controls.timing != 0, controls.bank);
            rack.beginBlock(goodBpm, playing, hasBeat, at, settings);
            const int end = offset + count;
            for (int i = offset; i < end; ++i) {
                const orbit::Stereo dry{left[i], right ? right[i] : left[i]};
                const auto frame = memory.tick(chain.tick(motion.tick(rack.tick(dry, engine.tick(dry)))));
                left[i] = right ? frame.left : (frame.left + frame.right) * 0.5f;
                if (right) right[i] = frame.right;
                maxLevel = std::max({maxLevel, std::abs(frame.left), std::abs(frame.right)});
            }
            last = controls;
            offset = end;
        }
        uint64_t display = last.buttons | (static_cast<uint64_t>(last.options) << 8) |
                           (static_cast<uint64_t>(last.rhythm) << 11);
        for (size_t i = 0; i < last.axes.size(); ++i)
            display |= static_cast<uint64_t>(std::lround(last.axes[i] * 127.0f) + 127) << (27 + i * 8);
        uiFrame.store(display, std::memory_order_relaxed);
        const auto& visibleChain = chain.queued() ? chain.requestedEffects() : chain.soundingEffects();
        uint32_t chainStatus = static_cast<uint32_t>(chainPreset | (chain.queued() ? 128 : 0));
        for (size_t i=0; i<visibleChain.size(); ++i)
            chainStatus |= static_cast<uint32_t>(visibleChain[i]) << ((i+1)*8);
        uiChain.store(chainStatus,std::memory_order_relaxed);
        const auto memoryPad=memory.freezeActivity();
        const auto memoryGlitch=memory.glitchActivity();
        const auto activity=static_cast<uint32_t>(std::lround(memoryPad*255.0f))
            | (static_cast<uint32_t>(std::lround(memoryGlitch*255.0f))<<8)
            | (static_cast<uint32_t>(memory.capturing())<<16);
        uiMemory.store(activity,std::memory_order_relaxed);
        const float displayedPhase = memoryActive ? memoryPad : chainPreset ? chain.phase() : motion.phase();
        const float displayedStereo = memoryActive ? memoryGlitch*2.0f-1.0f : chainPreset ? chain.stereo() : motion.signalB();
        const auto flags = (motionSettings.wet > 0 || chain.sounding() || memory.capturing() ? ORBIT_STATUS_MOTION : 0) |
                           (motionSettings.autopilot ? ORBIT_STATUS_AUTOPILOT : 0);
        const auto packed = static_cast<uint32_t>(motion.effect() | (static_cast<int>(readMotion(presetParameter)) << 3))
                          | (static_cast<uint32_t>(std::lround(displayedPhase * 255.0f)) << 8)
                          | (static_cast<uint32_t>(std::lround((displayedStereo + 1.0f) * 127.0f)) << 16)
                          | (static_cast<uint32_t>(flags) << 24);
        uiMotion.store(packed, std::memory_order_relaxed);
        uiLevel.store(maxLevel, std::memory_order_relaxed);
        uiStep.store(rack.activeStep(), std::memory_order_relaxed);
        uiReplaying.store(replaying, std::memory_order_relaxed);
    }

    void getStateInformation(juce::MemoryBlock& bytes) override
    {
        auto copy = state.copyState();
        copy.setProperty("pairCode", static_cast<int>(code.load()), nullptr);
        copy.setProperty("rhythmPattern", static_cast<int>(rhythmPattern()), nullptr);
        copy.setProperty("performanceTake", encodeTake(take.snapshot()), nullptr);
        copy.setProperty("replayTake", take.replayEnabled(), nullptr);
        if (auto xml = copy.createXml()) copyXmlToBinary(*xml, bytes);
    }

    void setStateInformation(const void* bytes, int count) override
    {
        auto xml = getXmlFromBinary(bytes, count);
        if (!xml || !xml->hasTagName(state.state.getType())) return;
        auto tree = juce::ValueTree::fromXml(*xml);
        link->disarm(instance);
        const int saved = tree.getProperty("pairCode", static_cast<int>(code.load()));
        if (saved >= 100000 && saved <= 999999) code.store(static_cast<uint32_t>(saved));
        rhythm.store(static_cast<uint16_t>(static_cast<int>(tree.getProperty("rhythmPattern", 0))), std::memory_order_relaxed);
        pendingTap.store(false, std::memory_order_relaxed);
        take.restore(decodeTake(tree.getProperty("performanceTake").toString()),
                     static_cast<bool>(tree.getProperty("replayTake", false)));
        tree.removeProperty("performanceTake", nullptr);
        tree.removeProperty("replayTake", nullptr);
        // Fill absent parameters with factory defaults when an older project is loaded.
        for (auto* base : getParameters()) {
            auto* parameter = dynamic_cast<juce::RangedAudioParameter*>(base);
            if (parameter == nullptr) continue;
            const auto id = parameter->getParameterID();
            bool exists = false;
            for (const auto child : tree)
                if (child.getProperty("id").toString() == id) exists = true;
            if (!exists) {
                juce::ValueTree value("PARAM");
                value.setProperty("id", id, nullptr);
                value.setProperty("value", parameter->convertFrom0to1(parameter->getDefaultValue()), nullptr);
                tree.addChild(value, -1, nullptr);
            }
        }
        state.replaceState(tree);
    }

    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    int pairCode() const { return static_cast<int>(code.load()); }
    bool arm() { return link->arm(code.load(), instance, bankIndex()); }
    bool armed() { return link->isArmed(instance); }
    OrbitLink::Live remote() const { return link->live(instance); }
    int buttonState() const
    {
        return showingPlayback() ? static_cast<int>(uiFrame.load(std::memory_order_relaxed) & 255) :
                               remote().buttons | manual.load(std::memory_order_relaxed);
    }
    uint8_t visibleOptions() const
    {
        return showingPlayback() ? static_cast<uint8_t>((uiFrame.load(std::memory_order_relaxed) >> 8) & 7) : optionFlags();
    }
    uint16_t visibleRhythm() const
    {
        return showingPlayback() ? static_cast<uint16_t>((uiFrame.load(std::memory_order_relaxed) >> 11) & 65535u) : rhythmPattern();
    }

    bool showingPlayback() const { return replayingNow() || uiAutoFlip.load(std::memory_order_relaxed); }
    bool replayingNow() const { return uiReplaying.load(std::memory_order_relaxed); }
    bool replayEnabled() const { return take.replayEnabled(); }
    bool recordEnabled() const { return take.recordEnabled(); }
    orbit::PerformanceTake::Status takeStatus() const { return take.currentStatus(); }
    int takeGestures() const { return take.eventCount(); }
    float takeStart() const { return take.shownStart(); }
    float takeEnd() const { return take.shownEnd(); }
    void toggleRecord() { take.setRecord(!take.recordEnabled()); }
    void toggleReplay() { if (take.eventCount() > 0) take.setReplay(!take.replayEnabled()); }
    void localButtons(int held) { manual.store(held, std::memory_order_relaxed); }
    void registerTap() { pendingTap.store(true, std::memory_order_relaxed); }
    void clearRhythm() { rhythm.store(0, std::memory_order_relaxed); pendingTap.store(false, std::memory_order_relaxed); }
    void editRhythm(int step) { rhythm.fetch_xor(static_cast<uint16_t>(1u << step), std::memory_order_relaxed); }
    uint16_t rhythmPattern() const { return rhythm.load(std::memory_order_relaxed); }
    float level() const { return uiLevel.load(std::memory_order_relaxed); }
    int step() const { return uiStep.load(std::memory_order_relaxed); }
    uint8_t optionFlags() const
    {
        return static_cast<uint8_t>((answerParameter->load(std::memory_order_relaxed) > 0.5f ? ORBIT_OPTION_ANSWER : 0)
             | (bassParameter->load(std::memory_order_relaxed) > 0.5f ? ORBIT_OPTION_BASS : 0)
             | (sceneParameter->load(std::memory_order_relaxed) > 0.5f ? ORBIT_OPTION_SCENE : 0));
    }
    void setAxes(bool left, float x, float y, bool active)
    {
        if (left) {
            leftMouseX.store(x, std::memory_order_relaxed);
            leftMouseY.store(y, std::memory_order_relaxed);
            leftActive.store(active, std::memory_order_relaxed);
            if (!active) notify("scenePosition", x);
        } else {
            mouseX.store(x, std::memory_order_relaxed);
            mouseY.store(y, std::memory_order_relaxed);
            rightActive.store(active, std::memory_order_relaxed);
        }
    }

    std::array<float, 4> displayAxes() const
    {
        const auto controller = remote();
        auto values = controller.axes;
        if (showingPlayback()) {
            const auto saved = uiFrame.load(std::memory_order_relaxed);
            for (size_t i = 0; i < values.size(); ++i)
                values[i] = (static_cast<int>((saved >> (27 + i * 8)) & 255) - 127) / 127.0f;
            return values;
        }
        if (leftActive.load(std::memory_order_relaxed)) {
            values[0] = leftMouseX.load(std::memory_order_relaxed);
            values[1] = leftMouseY.load(std::memory_order_relaxed);
        } else if (!controller.connected) values[0] = scenePosition->load(std::memory_order_relaxed);
        if (rightActive.load(std::memory_order_relaxed)) {
            values[2] = mouseX.load(std::memory_order_relaxed);
            values[3] = mouseY.load(std::memory_order_relaxed);
        }
        return values;
    }

    int selectedChain() const { return static_cast<int>(readMotion(chainChoice)); }
    uint32_t memoryDisplay() const { return uiMemory.load(std::memory_order_relaxed); }
    uint32_t chainDisplay() const { return uiChain.load(std::memory_order_relaxed); }
    void selectChain(int preset)
    {
        if (preset >= 0 && preset <= ORBIT_CHAIN_GLASS_MEMORY && preset != ORBIT_CHAIN_ROLL)
            notify("chainChoice",static_cast<float>(preset));
    }
    void rollChain()
    {
        const int previous = selectedChain() / 16;
        int seed = 1 + random.nextInt(ORBIT_CHAIN_MAX_SEED);
        const auto oldRecipe = orbit::chainRecipe(selectedChain() % 16, static_cast<uint32_t>(previous));
        if (orbit::chainRecipe(ORBIT_CHAIN_ROLL, static_cast<uint32_t>(seed)).effects == oldRecipe.effects) {
            for (int tries = 0; tries < 8; ++tries) {
                seed = seed % ORBIT_CHAIN_MAX_SEED + 1;
                if (orbit::chainRecipe(ORBIT_CHAIN_ROLL, static_cast<uint32_t>(seed)).effects != oldRecipe.effects)
                    break;
            }
        }
        notify("chainChoice",static_cast<float>(seed * 16 + ORBIT_CHAIN_ROLL));
    }

    uint32_t motionDisplay() const { return uiMotion.load(std::memory_order_relaxed); }

    void applyMotionPreset(int index)
    {
        if (index < 0 || index >= ORBIT_SCENE_COUNT) return;
        notify("motionPreset", static_cast<float>(index));
        if (!index) return;
        const auto& p = orbit::motionPresets[static_cast<size_t>(index - 1)];
        notify("motionEffect", static_cast<float>(p.effect));
        notify("motionWet", p.wet);
        notify("lfoShapeA", static_cast<float>(p.shapeA));
        notify("lfoRateA", static_cast<float>(p.rateA));
        notify("lfoDepthA", p.depthA);
        notify("lfoShapeB", static_cast<float>(p.shapeB));
        notify("lfoRateB", static_cast<float>(p.rateB));
        notify("lfoDepthB", p.depthB);
        notify("autopilotBars", p.bars == 4 ? 2.0f : p.bars == 2 ? 1.0f : 0.0f);
        notify("autopilot", p.autoPlay ? 1.0f : 0.0f);
    }
    void toggleAutopilot()
    {
        const bool enabled = readMotion(autopilotParameter) > .5f;
        if (!enabled && selectedChain() == 0 && readMotion(wetParameter) <= .001f) notify("motionWet", .42f);
        notify("autopilot", enabled ? 0.0f : 1.0f);
    }

    juce::AudioProcessorValueTreeState state;

private:
    static float readMotion(const std::atomic<float>* parameter)
    {
        return parameter->load(std::memory_order_relaxed);
    }

    orbit::RackControls makeRack(const orbit::TakeControls& values) const
    {
        const auto buttons = values.buttons;
        const auto rightX = values.axes[ORBIT_RX];
        orbit::RackControls settings;
        settings.half = (buttons & ORBIT_HALF) != 0;
        settings.freeze = (buttons & ORBIT_FREEZE) != 0;
        settings.phrase = (buttons & (ORBIT_PHRASE | localGlide)) != 0;
        settings.answer = (values.options & ORBIT_OPTION_ANSWER) != 0;
        settings.bass = (values.options & ORBIT_OPTION_BASS) != 0;
        settings.scene = (values.options & ORBIT_OPTION_SCENE) != 0;
        settings.glide = !settings.freeze && std::abs(rightX) > 0.06f ? rightX :
                         ((buttons & localGlide) != 0 ? 1.0f : 0.0f);
        settings.speed = values.axes[ORBIT_RY];
        settings.scan = rightX;
        settings.spread = values.axes[ORBIT_RY];
        settings.morph = values.axes[ORBIT_LX];
        settings.smear = std::max((buttons & localSmear) != 0 ? 0.88f : 0.0f, values.axes[ORBIT_LY]);
        settings.depth = mixParameter->load(std::memory_order_relaxed);
        settings.answerEighths = values.answerDelay ? 2 : 1;
        settings.rhythm = values.rhythm;
        return settings;
    }

    int bankIndex() const { return static_cast<int>(bankParameter->load(std::memory_order_relaxed)); }
    void notify(const char* id, float value)
    {
        auto* parameter = state.getParameter(id);
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
        parameter->endChangeGesture();
    }

    void timerCallback() override
    {
        const int local = bankIndex();
        const auto update = link->sync(instance, local, optionFlags(), rhythmPattern(), motionDisplay(), chainDisplay());
        if (update.bank != local) notify("bank", static_cast<float>(update.bank));
        const auto& p = update.presses;
        if (p[ORBIT_CLEAR]) clearRhythm();
        if (p[ORBIT_TAP]) registerTap();
        if (p[ORBIT_ANSWER] & 1) notify("answer", 1.0f - answerParameter->load());
        if (p[ORBIT_BASS] & 1) notify("bass", 1.0f - bassParameter->load());
        if (p[ORBIT_CHAIN_RANDOM]) rollChain();
        const int step = static_cast<int>(p[ORBIT_CHAIN_NEXT]) - p[ORBIT_CHAIN_PREV];
        if (step != 0) {
            const int current = selectedChain() % 16;
            const int from = current >= ORBIT_CHAIN_LOOP_FLIP ? current-2 :
                             current <= ORBIT_CHAIN_PRESETS ? current : 0;
            const int total = ORBIT_CHAIN_GLASS_MEMORY-1;
            const int selected = ((from + step) % total + total) % total;
            selectChain(selected > ORBIT_CHAIN_PRESETS ? selected+2 : selected);
        }
        if (p[ORBIT_AUTOPILOT] & 1) toggleAutopilot();
        if (p[ORBIT_SCENE] & 1) notify("scene", 1.0f - sceneParameter->load());
    }

    static juce::AudioProcessorValueTreeState::ParameterLayout parameters()
    {
        juce::AudioProcessorValueTreeState::ParameterLayout params;
        params.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"mix", 1}, "Effect Mix", 0.0f, 1.0f, 1.0f));
        params.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"feedback", 1}, "Echo Feedback", 0.0f, 0.72f, 0.40f));
        params.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"timing", 1}, "Phrase Timing",
                     juce::StringArray{"On Press", "Beat Four"}, 0));
        juce::StringArray banks;
        for (auto* name : orbit_bank_names) banks.add(name);
        params.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"bank", 1}, "Phrase Bank", banks, 0));
        params.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"answer", 2}, "Answer Back", false));
        params.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"bass", 2}, "Bass Protect", false));
        params.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"scene", 2}, "Scene Morph", false));
        params.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"scenePosition", 2}, "Scene Position", -1.0f, 1.0f, 0.0f));
        params.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"answerDelay", 2}, "Answer Time",
                     juce::StringArray{"1/8 note", "1/4 note"}, 1));
        const auto addChoice = [&params](const char* id, const char* name, const juce::StringArray& choices, int value) {
            params.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{id, 3}, name, choices, value));
        };
        const auto addDepth = [&params](const char* id, const char* name, float initial) {
            params.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{id, 3}, name, 0.0f, 1.0f, initial));
        };
        juce::StringArray motionEffects, motionScenes;
        for (auto* name : orbit_motion_names) motionEffects.add(name);
        for (auto* name : orbit_scene_names) motionScenes.add(name);
        addChoice("motionPreset", "Motion Scene", motionScenes, 0);
        addChoice("motionEffect", "Motion Effect", motionEffects, 0);
        params.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"autopilot", 3}, "Autopilot", false));
        addChoice("autopilotBars", "Autopilot Cycle", {"1 bar", "2 bars", "4 bars"}, 0);
        const juce::StringArray shapes{"Sine", "Triangle", "Ramp"};
        const juce::StringArray rates{"1/8 note", "1/4 note", "1/2 note", "1 bar", "2 bars"};
        addChoice("lfoShapeA", "LFO A Shape", shapes, 0);
        addChoice("lfoRateA", "LFO A Rate", rates, 2);
        addChoice("lfoShapeB", "LFO B Shape", shapes, 0);
        addChoice("lfoRateB", "LFO B Rate", rates, 3);
        addDepth("motionWet", "Motion Wet", 0.0f);
        addDepth("lfoDepthA", "LFO A Depth", .4f);
        addDepth("lfoDepthB", "LFO B Depth", .3f);
        params.add(std::make_unique<juce::AudioParameterInt>(juce::ParameterID{"chainChoice", 4},
                   "Chain selection", 0, ORBIT_CHAIN_MAX_SEED * 16 + ORBIT_CHAIN_ROLL, 0,
                   juce::AudioParameterIntAttributes().withAutomatable(false)));
        juce::StringArray chainEffects;
        for (auto* name : orbit_chain_effects) chainEffects.add(name);
        for (const auto id : {"chainSlotA","chainSlotB","chainSlotC"})
            addChoice(id,id,chainEffects,0);
        const auto addMemory = [&params](const char* id,const char* label,float start) {
            params.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{id,5},label,0.0f,1.0f,start));
        };
        addMemory("memorySensitivity","Memory Sensitivity",.64f);
        addMemory("memorySize","Memory Size",.46f);
        addMemory("memoryMix","Memory Mix",.73f);
        return params;
    }

    std::atomic<float>* const mixParameter = state.getRawParameterValue("mix");
    std::atomic<float>* const feedbackParameter = state.getRawParameterValue("feedback");
    std::atomic<float>* const timingParameter = state.getRawParameterValue("timing");
    std::atomic<float>* const bankParameter = state.getRawParameterValue("bank");
    std::atomic<float>* const answerParameter = state.getRawParameterValue("answer");
    std::atomic<float>* const bassParameter = state.getRawParameterValue("bass");
    std::atomic<float>* const sceneParameter = state.getRawParameterValue("scene");
    std::atomic<float>* const scenePosition = state.getRawParameterValue("scenePosition");
    std::atomic<float>* const answerDelay = state.getRawParameterValue("answerDelay");
    std::atomic<float>* const effectParameter = state.getRawParameterValue("motionEffect");
    std::atomic<float>* const shapeAParameter = state.getRawParameterValue("lfoShapeA");
    std::atomic<float>* const shapeBParameter = state.getRawParameterValue("lfoShapeB");
    std::atomic<float>* const rateAParameter = state.getRawParameterValue("lfoRateA");
    std::atomic<float>* const rateBParameter = state.getRawParameterValue("lfoRateB");
    std::atomic<float>* const barsParameter = state.getRawParameterValue("autopilotBars");
    std::atomic<float>* const wetParameter = state.getRawParameterValue("motionWet");
    std::atomic<float>* const depthAParameter = state.getRawParameterValue("lfoDepthA");
    std::atomic<float>* const depthBParameter = state.getRawParameterValue("lfoDepthB");
    std::atomic<float>* const autopilotParameter = state.getRawParameterValue("autopilot");
    std::atomic<float>* const presetParameter = state.getRawParameterValue("motionPreset");
    std::atomic<uint32_t> code{static_cast<uint32_t>(100000 + juce::Random::getSystemRandom().nextInt(900000))};
    const uint32_t instance = 1u + (nextInstance.fetch_add(1, std::memory_order_relaxed) % 0x00fffffeu);
    std::atomic<int> manual{0}, uiStep{0};
    std::atomic<uint16_t> rhythm{0};
    std::atomic<bool> pendingTap{false}, leftActive{false}, rightActive{false};
    std::atomic<float> mouseX{0}, mouseY{0}, leftMouseX{0}, leftMouseY{0}, uiLevel{0};
    juce::SharedResourcePointer<OrbitLink> link;
    std::atomic<uint64_t> uiFrame{0};
    std::atomic<bool> uiReplaying{false}, uiAutoFlip{false};
    orbit::PerformanceTake take;
    double sampleRate = 48000, priorTimelineEnd = 0;
    bool hadTimelineClock = false;
    orbit::Engine engine;
    orbit::PerformanceRack rack;
    orbit::MotionRack motion;
    orbit::ChainRack chain;
    orbit::ImpulseMemory memory;
    std::atomic<uint32_t> uiMemory{0};
    std::atomic<float>* const memorySensitivity=state.getRawParameterValue("memorySensitivity");
    std::atomic<float>* const memorySize=state.getRawParameterValue("memorySize");
    std::atomic<float>* const memoryMix=state.getRawParameterValue("memoryMix");
    std::atomic<uint32_t> uiChain{0};
    juce::Random random;
    std::atomic<float>* const chainChoice = state.getRawParameterValue("chainChoice");
    std::atomic<float>* const chainSlotA = state.getRawParameterValue("chainSlotA");
    std::atomic<float>* const chainSlotB = state.getRawParameterValue("chainSlotB");
    std::atomic<float>* const chainSlotC = state.getRawParameterValue("chainSlotC");
    std::atomic<uint32_t> uiMotion{0};
};

#include "PerformanceEditor.inc"

juce::AudioProcessorEditor* Processor::createEditor() { return new Editor(*this); }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
