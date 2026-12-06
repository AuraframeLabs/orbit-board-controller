#pragma once
#include "MotionRack.h"
#include "SpectralSmear.h"
#include "ChainNames.h"

namespace orbit {

struct ChainRecipe {
    std::array<int, 3> effects{};
    int rateA = 1, rateB = 3, shapeA = 0, shapeB = 1;
    float wet = .55f, depthA = .35f, depthB = .28f;
};

inline ChainRecipe chainRecipe(int preset, uint32_t seed)
{
    constexpr std::array<ChainRecipe,ORBIT_CHAIN_PRESETS> factory{{
        {{CHAIN_TAPE,CHAIN_REVERSE,CHAIN_DIFFUSE},2,4,0,1,.59f,.35f,.30f},
        {{CHAIN_LOWPASS,CHAIN_HALF,CHAIN_PLATE},2,3,1,0,.61f,.25f,.26f},
        {{CHAIN_FOLDBACK,CHAIN_RATCHET,CHAIN_GATED},1,3,1,0,.44f,.44f,.32f},
        {{CHAIN_TUBE,CHAIN_SPECTRAL,CHAIN_HALL},3,4,0,0,.61f,.28f,.31f},
        {{CHAIN_PHASER,CHAIN_GRAIN_CLOUD,CHAIN_DIGITAL},2,3,0,1,.56f,.35f,.24f},
        {{CHAIN_BANDPASS,CHAIN_GRAIN_FREEZE,CHAIN_REVERSE_VERB},3,4,1,0,.63f,.33f,.30f},
        {{CHAIN_SOFT_CLIP,CHAIN_STUTTER,CHAIN_BUCKET},1,3,1,1,.51f,.39f,.24f},
        {{CHAIN_CHORUS,CHAIN_GRAIN_STRETCH,CHAIN_TAPE_ECHO},3,4,0,0,.53f,.30f,.35f}
    }};
    if (preset > 0 && preset <= ORBIT_CHAIN_PRESETS) return factory[static_cast<size_t>(preset-1)];
    if (preset == ORBIT_CHAIN_LOOP_FLIP) return {{CHAIN_TAPE,CHAIN_OFF,CHAIN_DIFFUSE},2,3,0,1,.29f,.20f,.24f};
    if (preset != ORBIT_CHAIN_ROLL) return {};
    const auto next = [&seed](uint32_t range) {
        seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
        return seed % range;
    };
    // Short memory and fixed pitch keep a roll close to the source harmony.
    constexpr std::array<int,7> tones{CHAIN_TAPE,CHAIN_TUBE,CHAIN_SOFT_CLIP,CHAIN_LOWPASS,
                                     CHAIN_HIGHPASS,CHAIN_BANDPASS,CHAIN_PHASER};
    constexpr std::array<int,3> pulses{CHAIN_TREMOLO,CHAIN_PAN,CHAIN_RATCHET};
    constexpr std::array<int,4> spaces{CHAIN_ROOM,CHAIN_GATED,CHAIN_SPRING,CHAIN_PLATE};
    ChainRecipe result;
    result.effects = {tones[next(tones.size())],pulses[next(pulses.size())],spaces[next(spaces.size())]};
    result.rateA = static_cast<int>(next(3)+1);
    result.rateB = static_cast<int>(next(3)+2);
    result.shapeA = static_cast<int>(next(2));
    result.shapeB = static_cast<int>(next(2));
    result.wet = .34f + .015f * static_cast<float>(next(12));
    result.depthA = .23f + .02f * static_cast<float>(next(9));
    result.depthB = .18f + .02f * static_cast<float>(next(9));
    return result;
}

class ChainRack {
public:
    void prepare(double sampleRate)
    {
        rate = std::max(8000.0,sampleRate);
        gainStep = static_cast<float>(1.0 / (rate * .022));
        split = static_cast<float>(1.0 - std::exp(-tau * 140.0 / rate));
        for (auto& stage : stages) stage.prepare(rate);
        reset();
    }

    void reset()
    {
        for (auto& stage : stages) stage.reset();
        requested = {};
        active = {};
        inputLow = outputLow = {};
        position = 0;
        gain = lfoBlend = 0;
        preset = seed = 0;
        customEffects = {};
        pendingAt = 0;
        pending = false;
    }

    void begin(double bpm, bool clock, double beat, int nextPreset, int newSeed, bool runLfos, const std::array<int,3>& custom = {})
    {
        beatStep = bpm / (60.0 * rate);
        framesPerBeat = rate * 60.0 / std::clamp(bpm,30.0,300.0);
        if (clock) position = beat;
        if (nextPreset != preset || (nextPreset == ORBIT_CHAIN_ROLL && newSeed != seed) ||
            (nextPreset == ORBIT_CHAIN_CUSTOM && custom != customEffects)) {
            requested = chainRecipe(nextPreset,static_cast<uint32_t>(std::max(1,newSeed)));
            if (nextPreset == ORBIT_CHAIN_CUSTOM) requested.effects = custom;
            customEffects = custom;
            // With the transport moving, wait for the next bar before fading.
            pendingAt = clock ? std::ceil((position - 1.0e-7) / 4.0) * 4.0 : position;
            pending = true;
            preset = nextPreset;
            seed = newSeed;
        } else if (!clock && pending) pendingAt = position;
        lfos = runLfos;
    }

    void reposition(double beat)
    {
        if (pending) pendingAt = std::ceil((beat - 1.0e-7) / 4.0) * 4.0;
        for (auto& stage : stages) stage.reset();
    }

    Stereo tick(Stereo in)
    {
        const auto beat = position;
        position += beatStep;
        if (pending && beat >= pendingAt - 1.0e-7) {
            gain = std::max(0.0f,gain-gainStep);
            if (gain == 0.0f) {
                active = requested;
                for (auto& stage : stages) stage.reset();
                pending = false;
            }
        } else if (sounding()) {
            gain = std::min(1.0f,gain+gainStep);
        }

        if (!sounding()) return in;
        const float phaseA = phaseFor(beat,active.rateA);
        const float phaseB = phaseFor(beat,active.rateB);
        const float a = wave(active.shapeA,phaseA);
        const float b = wave(active.shapeB,phaseB);
        lfoBlend += ((lfos ? 1.0f : 0.0f) - lfoBlend) * gainStep;
        shownA = phaseA;
        shownB = b;

        auto wet = in;
        for (size_t i=0;i<stages.size();++i)
            wet = stages[i].tick(active.effects[i],wet,beat,framesPerBeat,
                                 a * lfoBlend * active.depthA,b * lfoBlend * active.depthB);
        inputLow = blend(inputLow,in,split);
        outputLow = blend(outputLow,wet,split);
        const float pan = b * active.depthB * lfoBlend;
        wet.left = (wet.left-outputLow.left)*(1.0f-std::max(0.0f,pan))+inputLow.left;
        wet.right = (wet.right-outputLow.right)*(1.0f+std::min(0.0f,pan))+inputLow.right;
        const float amount = gain * active.wet * (1.0f - lfoBlend * active.depthA * (.5f-.5f*a));
        return blend(in,wet,amount);
    }

    const std::array<int,3>& soundingEffects() const { return active.effects; }
    const std::array<int,3>& requestedEffects() const { return requested.effects; }
    float phase() const { return shownA; }
    float stereo() const { return shownB; }
    bool sounding() const
    {
        return active.effects[0] != CHAIN_OFF || active.effects[1] != CHAIN_OFF || active.effects[2] != CHAIN_OFF;
    }
    bool queued() const { return pending; }

private:
    static constexpr double tau = 6.283185307179586;
    static double wrap(double x,double period) { return x - std::floor(x/period)*period; }
    static float phaseFor(double beat,int rateIndex)
    {
        constexpr std::array<double,5> periods{.5,1,2,4,8};
        const double period = periods[static_cast<size_t>(rateIndex)];
        return static_cast<float>(wrap(beat,period)/period);
    }
    static float wave(int shape,float phase)
    {
        return shape == 1 ? 1.0f-4.0f*std::abs(phase-.5f) : static_cast<float>(std::sin(tau*phase));
    }
    static Stereo blend(Stereo a,Stereo b,float mix)
    {
        return {a.left+(b.left-a.left)*mix,a.right+(b.right-a.right)*mix};
    }
    static Stereo scale(Stereo a,float value) { return {a.left*value,a.right*value}; }
    static Stereo add(Stereo a,Stereo b) { return {a.left+b.left,a.right+b.right}; }
    static Stereo minus(Stereo a,Stereo b) { return {a.left-b.left,a.right-b.right}; }
    static Stereo swap(Stereo a) { return {a.right,a.left}; }
    static Stereo saturate(Stereo a) { return {std::clamp(a.left,-1.0f,1.0f),std::clamp(a.right,-1.0f,1.0f)}; }

    class Stage {
    public:
        void prepare(double sampleRate)
        {
            rate = sampleRate;
            history.resize(static_cast<size_t>(sampleRate*5.0)+3);
            spectral.prepare(rate);
            reset();
        }

        void reset()
        {
            cursor = valid = 0;
            low = high = feedback = {};
            allpass = {};
            spectral.reset();
            grainAnchor = 0;
            frozen = false;
        }

        Stereo tick(int effect,Stereo in,double beat,double beatFrames,float a,float b)
        {
            const Stereo prior = feedback;
            feedback = {};
            const auto write = cursor;
            Stereo result;
            if (effect <= CHAIN_PAN) result = tone(effect,in,beat,a,b);
            else if (effect <= CHAIN_GRAIN_STRETCH) result = timing(effect,in,beat,beatFrames,a);
            else if (effect == CHAIN_SPECTRAL) result = blend(in,add(in,spectral.tick(in,.73f)),.65f);
            else if (effect <= CHAIN_PINGPONG) result = delay(effect,in,beatFrames,a,prior);
            else result = reverb(effect,in,beat,beatFrames,b,prior);
            history[write] = add(in,feedback);
            if (++cursor == history.size()) cursor = 0;
            valid = std::min(valid+1,history.size()-2);
            return result;
        }

    private:
        Stereo read(double offset) const
        {
            if (offset < 1.0 || offset >= static_cast<double>(valid)) return {};
            const auto frames = static_cast<size_t>(offset);
            const auto i = (cursor+history.size()-frames)%history.size();
            const auto previous = i == 0 ? history.size()-1 : i-1;
            return blend(history[i],history[previous],static_cast<float>(offset-frames));
        }

        Stereo filter(Stereo in, float alpha)
        {
            low = blend(low,in,alpha);
            return low;
        }

        Stereo tone(int effect,Stereo in,double beat,float a,float b)
        {
            switch (effect) {
            case CHAIN_TAPE: {
                const auto round = [](float x) { const float y=x*1.8f; return y/(1.0f+.57f*std::abs(y)); };
                return blend(in,filter({round(in.left),round(in.right)},.41f),.57f);
            }
            case CHAIN_TUBE: {
                const auto transfer = [](float x) { const float y=1.9f*x+.15f; return (y/(1.0f+std::abs(y))-.130435f)*1.15f; };
                const Stereo distorted{transfer(in.left),transfer(in.right)};
                high = blend(high,distorted,.0007f);
                return blend(in,minus(distorted,high),.62f);
            }
            case CHAIN_SOFT_CLIP: {
                const auto clip = [](float x) { const float v=std::clamp(x*1.9f,-1.0f,1.0f); return v-v*v*v/3.0f; };
                return blend(in,{clip(in.left),clip(in.right)},.69f);
            }
            case CHAIN_FOLDBACK: {
                const auto fold = [](float x) { return .54f-std::abs(static_cast<float>(wrap(x*2.65+.54,2.16))-1.08f); };
                return blend(in,{fold(in.left),fold(in.right)},.48f);
            }
            case CHAIN_LOWPASS:
                return blend(in,filter(in,.07f+(.027f*a)),.72f);
            case CHAIN_HIGHPASS:
                return blend(in,minus(in,filter(in,.033f+.011f*a)),.68f);
            case CHAIN_BANDPASS: {
                const auto bottom = filter(in,.035f+.01f*a);
                high = blend(high,in,.23f+.06f*a);
                return blend(in,minus(high,bottom),.65f);
            }
            case CHAIN_COMB:
                return blend(in,add(in,scale(read(rate*.005),-.62f)),.56f);
            case CHAIN_CHORUS:
            case CHAIN_FLANGER: {
                const bool flange = effect == CHAIN_FLANGER;
                const float spread = flange ? .0018f : .0038f;
                const double speed = flange ? .5 : .25;
                const double delay = flange ? .0036 : .016;
                const auto left = read(rate*(delay+spread*std::sin(beat*tau*speed)));
                const auto right = read(rate*(delay+spread*std::cos(beat*tau*speed)));
                return blend(in,{left.left,right.right},flange ? .36f : .29f);
            }
            case CHAIN_PHASER: {
                const float coefficient = .46f + .19f*a;
                auto signal = in;
                for (auto& stage : allpass) {
                    const auto out = minus(stage,scale(signal,coefficient));
                    stage = add(signal,scale(out,coefficient));
                    signal = out;
                }
                return blend(in,signal,.39f);
            }
            case CHAIN_TREMOLO:
                return scale(in,.87f+.12f*static_cast<float>(std::sin(beat*tau*2.0))+.085f*a);
            case CHAIN_PAN: {
                const float pan = .22f*static_cast<float>(std::sin(beat*tau*.5))+.28f*b;
                return {in.left*(1.0f-std::max(0.0f,pan)),in.right*(1.0f+std::min(0.0f,pan))};
            }
            default:
                return in;
            }
        }

        Stereo timing(int effect,Stereo in,double beat,double beatFrames,float a)
        {
            if (effect == CHAIN_GRAIN_FREEZE || effect == CHAIN_GRAIN_STRETCH || effect == CHAIN_GRAIN_CLOUD) {
                constexpr double grainSeconds = .076;
                const double grainFrames = rate*grainSeconds;
                if (!frozen && valid > rate*.24) {
                    grainAnchor=cursor;
                    frozen=true;
                }
                if (!frozen) return in;
                const double p = wrap(beat*beatFrames/grainFrames,1);
                const double q = wrap(p+.5,1);
                const float window = .5f-.5f*static_cast<float>(std::cos(tau*p));
                double lag = grainFrames*(effect==CHAIN_GRAIN_CLOUD ? 2.3 : 1.7);
                if (effect == CHAIN_GRAIN_STRETCH)
                    lag += wrap(beat,.5)*beatFrames*.5;
                if (effect == CHAIN_GRAIN_FREEZE) {
                    if (wrap(beat,1) < 1.5/beatFrames) grainAnchor=cursor;
                    lag += (cursor+history.size()-grainAnchor)%history.size();
                }
                const auto first=read(lag+grainFrames*(1.0-p));
                const auto second=read(lag+grainFrames*(1.0-q)+grainFrames*.31);
                return blend(in,blend(second,first,window),.68f);
            }
            if (effect == CHAIN_RATCHET) {
                constexpr std::array<float,8> pattern{1,.23f,.82f,.47f,1,.22f,.76f,.54f};
                const double step = wrap(beat,2)*4.0;
                const size_t i=static_cast<size_t>(step);
                const float edge=static_cast<float>(std::min(1.0,(step-i)*14.0));
                return scale(in,pattern[(i+7)%8]+(pattern[i]-pattern[(i+7)%8])*edge);
            }
            const double period=effect==CHAIN_HALF ? 1.0 : effect==CHAIN_REVERSE ? .5 : .25;
            const double phase=wrap(beat,period)/period;
            const float edge=static_cast<float>(std::min({phase*14.0,(1.0-phase)*14.0,1.0}));
            double lag=beatFrames*(.5+phase*.5);
            if (effect==CHAIN_REVERSE) lag=beatFrames*(.5+phase);
            if (effect==CHAIN_STUTTER) {
                const double beatPhase=wrap(beat,.25);
                lag=beatFrames*(.125+beatPhase-wrap(beatPhase,.0625));
            }
            return blend(in,read(lag),edge*(.62f+.22f*a));
        }

        Stereo delay(int effect,Stereo in,double beatFrames,float a,Stereo prior)
        {
            const bool crossed=effect==CHAIN_PINGPONG;
            const double offset=beatFrames*(effect==CHAIN_BUCKET ? .5 : .75);
            auto tap=read(offset);
            if (effect==CHAIN_DIFFUSE) {
                const auto d1=read(offset+rate*.019),d2=swap(read(offset+rate*.037));
                tap=add(scale(tap,.56f),add(scale(d1,.29f),scale(d2,.24f)));
            }
            if (effect==CHAIN_TAPE_ECHO) tap=filter(saturate(scale(tap,1.21f)),.105f+.02f*a);
            if (effect==CHAIN_BUCKET) tap=filter(tap,.032f);
            if (crossed) tap=swap(tap);
            feedback=scale(tap,effect==CHAIN_DIGITAL?.31f:.37f);
            return add(scale(in,.84f),add(scale(tap,.58f),scale(prior,effect==CHAIN_DIFFUSE?.11f:0.0f)));
        }

        Stereo reverb(int effect,Stereo in,double beat,double beatFrames,float b,Stereo prior)
        {
            const bool hall=effect==CHAIN_HALL;
            const double size=hall?1.9:effect==CHAIN_ROOM?.65:effect==CHAIN_SPRING?.77:1.0;
            auto reflections=add(scale(read(rate*.029*size),.34f),scale(swap(read(rate*.043*size)),.26f));
            reflections=add(reflections,scale(read(rate*.071*size),effect==CHAIN_SPRING?-.24f:.20f));
            reflections=add(reflections,scale(swap(read(rate*.096*size)),.19f));
            if (effect==CHAIN_SPRING) {
                const auto body=filter(reflections,.15f);
                high=blend(high,body,.022f);
                reflections=minus(body,high);
            }
            if (hall || effect==CHAIN_PLATE) feedback=scale(reflections,hall?.57f:.40f);
            if (effect==CHAIN_GATED) {
                const double step=wrap(beat,.5)/.5;
                reflections=scale(reflections,static_cast<float>(std::clamp((.7-step)*14.0,0.0,1.0)));
            }
            if (effect==CHAIN_REVERSE_VERB) {
                const double phase=wrap(beat,.5)*2;
                reflections=scale(add(read(beatFrames*(.5+phase)),swap(read(beatFrames*(.57+phase)))),.37f);
                reflections=scale(reflections,static_cast<float>(phase*std::min(1.0,(1-phase)*24.0)));
            }
            return add(scale(in,.87f),add(scale(reflections,.66f+.16f*b),scale(prior,hall?.09f:0.0f)));
        }

        double rate=48000;
        size_t cursor=0,valid=0,grainAnchor=0;
        std::vector<Stereo> history;
        Stereo low{},high{},feedback{};
        std::array<Stereo,4> allpass{};
        SpectralSmear spectral;
        bool frozen=false;
    };

    std::array<Stage,3> stages;
    ChainRecipe requested,active;
    std::array<int,3> customEffects{};
    Stereo inputLow{},outputLow{};
    double rate=48000,position=0,framesPerBeat=24000,beatStep=0,pendingAt=0;
    float gain=0,gainStep=.001f,split=.018f,lfoBlend=0,shownA=0,shownB=0;
    int preset=0,seed=0;
    bool pending=false,lfos=false;
};

}
