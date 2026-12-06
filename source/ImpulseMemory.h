#pragma once
#include "Engine.h"
#include "ChainNames.h"

namespace orbit {

struct ImpulseSettings {
    float freeze = 0, glitch = 0, sensitivity = .56f, size = .45f, mix = .62f;
    bool motion = false;
};

inline ImpulseSettings impulseSettings(int preset,float sensitivity,float size,float mix,bool motion)
{
    ImpulseSettings out;
    if (preset==ORBIT_CHAIN_MEMORY_SWELL || preset==ORBIT_CHAIN_MEMORY_DUET || preset==ORBIT_CHAIN_GLASS_MEMORY)
        out.freeze=preset==ORBIT_CHAIN_MEMORY_SWELL ? 1.0f : .73f;
    if (preset==ORBIT_CHAIN_MEMORY_CUT || preset==ORBIT_CHAIN_MEMORY_DUET || preset==ORBIT_CHAIN_GLASS_MEMORY)
        out.glitch=preset==ORBIT_CHAIN_MEMORY_CUT ? 1.0f : .86f;
    out.sensitivity=sensitivity;
    out.size=size;
    out.mix=mix;
    out.motion=motion;
    return out;
}

class ImpulseMemory {
public:
    void prepare(double sampleRate)
    {
        rate = std::max(8000.0,sampleRate);
        for (auto& slot : voices)
            slot.audio.resize(static_cast<size_t>(rate*.31)+4);
        fastAmount = coefficient(.005);
        slowAmount = coefficient(.105);
        mixAmount = coefficient(.022);
        fadeStep = static_cast<float>(1.0/(rate*.040));
        reset();
    }

    void reset()
    {
        active=old=recording=-1;
        written=captureFrames=0;
        fast=slow=freezeMix=glitchMix=0;
        padMeter=glitchMeter=0;
        holdoff=0;
        onsetArmed=true;
        captured=0;
        position=0;
    }

    void begin(double bpm,bool sync,double beat,ImpulseSettings next)
    {
        if (sync) position=beat;
        beatFrames=rate*60.0/std::clamp(bpm,30.0,300.0);
        increment=1.0/beatFrames;
        config=next;
    }

    Stereo tick(Stereo input)
    {
        const double beat=position;
        position+=increment;
        const float level=std::max(std::abs(input.left),std::abs(input.right));
        fast+=(level-fast)*fastAmount;
        slow+=(level-slow)*slowAmount;
        const bool enabled=config.freeze>0 || config.glitch>0;
        const float excess=fast-slow;
        const float threshold=.012f+slow*(.74f-.53f*config.sensitivity)-.009f*config.sensitivity;
        const bool rising=fast>.011f && excess>threshold;
        if (holdoff>0) --holdoff;
        if (excess<threshold*.55f) onsetArmed=true;
        if (!enabled) recording=-1;
        if (enabled && rising && onsetArmed && holdoff==0 && recording<0 && old<0) {
            recording=active==0 ? 1 : 0;
            written=0;
            captureFrames=std::clamp(static_cast<int>(rate*(.086+.21*config.size)),32,
                                     static_cast<int>(voices[0].audio.size()));
            onsetArmed=false;
            holdoff=static_cast<int>(rate*(.25+.17*config.size));
        }
        if (recording>=0) {
            auto& slot=voices[static_cast<size_t>(recording)];
            slot.audio[static_cast<size_t>(written++)]=input;
            if (written>=captureFrames) {
                slot.count=written;
                slot.captured=beat;
                slot.launch=std::ceil((beat-1.0e-8)*4.0)*.25;
                slot.speedSubdivision=config.size>.57f?.5:.25;
                slot.number=++captured;
                old=active;
                active=recording;
                recording=-1;
                crossfade=old>=0 ? 0.0f : 1.0f;
            }
        }

        freezeMix+=(config.freeze*config.mix-freezeMix)*mixAmount;
        glitchMix+=(config.glitch*config.mix-glitchMix)*mixAmount;
        padMeter=glitchMeter=0;
        if (active<0) return input;
        if (std::max(freezeMix,glitchMix)<.00001f) {
            if (!enabled) active=old=-1;
            return input;
        }
        const auto current=render(voices[static_cast<size_t>(active)],beat);
        auto wet=current;
        if (old>=0) {
            const auto previous=render(voices[static_cast<size_t>(old)],beat);
            wet.pad=blend(previous.pad,current.pad,crossfade);
            wet.repeat=blend(previous.repeat,current.repeat,crossfade);
            wet.padGain=previous.padGain+(current.padGain-previous.padGain)*crossfade;
            wet.repeatGain=previous.repeatGain+(current.repeatGain-previous.repeatGain)*crossfade;
            crossfade=std::min(1.0f,crossfade+fadeStep);
            if (crossfade>=1.0f) old=-1;
        }
        padMeter=wet.padGain*freezeMix;
        glitchMeter=wet.repeatGain*glitchMix;
        const auto pad=blend(input,wet.pad,padMeter);
        return blend(pad,wet.repeat,glitchMeter);
    }

    unsigned count() const { return captured; }
    float freezeActivity() const { return padMeter; }
    float glitchActivity() const { return glitchMeter; }
    bool capturing() const { return recording>=0; }

private:
    static constexpr double tau=6.283185307179586;
    struct Capture {
        std::vector<Stereo> audio;
        int count=0;
        double captured=0, launch=0, speedSubdivision=.25;
        unsigned number=0;
    };
    struct Voices { Stereo pad{},repeat{}; float padGain=0,repeatGain=0; };

    float coefficient(double seconds) const { return static_cast<float>(1.0-std::exp(-1.0/(seconds*rate))); }
    static double wrap(double x,double period) { return x-std::floor(x/period)*period; }
    static Stereo blend(Stereo a,Stereo b,float amount)
    {
        return {a.left+(b.left-a.left)*amount,a.right+(b.right-a.right)*amount};
    }
    static Stereo sample(const Capture& slot,double offset)
    {
        const double position=std::clamp(offset,0.0,static_cast<double>(slot.count-1));
        const auto first=static_cast<size_t>(position);
        const auto second=std::min(first+1,static_cast<size_t>(slot.count-1));
        return blend(slot.audio[first],slot.audio[second],static_cast<float>(position-first));
    }
    Voices render(const Capture& slot,double beat) const
    {
        Voices out;
        const double age=beat-slot.captured;
        const double sustain=1.65+4.8*config.size;
        if (age<0 || age>sustain+.25) return out;
        if (freezeMix>.00001f && age<sustain) {
            const double grain=slot.count*.44;
            const double p=wrap(age*beatFrames,grain);
            const double q=wrap(p+grain*.5,grain);
            const float window=static_cast<float>(.5-.5*std::cos(tau*p/grain));
            const double lfo=config.motion?std::sin(beat*tau*.25):0.0;
            const auto a=sample(slot,p+slot.count*.19);
            const auto b=sample(slot,q+slot.count*.47);
            out.pad=blend(b,a,window);
            const auto mono=blend(out.pad,{out.pad.right,out.pad.left},static_cast<float>(.11+.09*lfo));
            out.pad=mono;
            out.padGain=static_cast<float>(std::clamp(std::min(age*9.0,(sustain-age)*.68),0.0,1.0)
                        *(.90+.10*lfo));
        }
        if (glitchMix>.00001f && beat>=slot.launch) {
            const double time=beat-slot.launch;
            const int cell=static_cast<int>(std::floor(time/slot.speedSubdivision+1.0e-8));
            constexpr std::array<float,8> accents{1,.73f,0,.88f,.60f,0,1,.41f};
            if (cell<static_cast<int>(accents.size())) {
                const double elapsed=wrap(time,slot.speedSubdivision)*beatFrames;
                const double length=std::min(slot.speedSubdivision*beatFrames*.90,slot.count*.72);
                if (elapsed<length) {
                    const double start=slot.count*((cell%3)*.08+.10);
                    const bool reverse=(cell+slot.number)%4==3;
                    out.repeat=sample(slot,start+(reverse?length-1.0-elapsed:elapsed));
                    const float edge=static_cast<float>(std::clamp(std::min(elapsed,length-elapsed)/(rate*.006),0.0,1.0));
                    const float pan=config.motion ? static_cast<float>(std::sin(beat*tau*.5)*.32) :
                                    ((cell&1)?-.16f:.16f);
                    out.repeat.left*=1.0f-std::max(0.0f,pan);
                    out.repeat.right*=1.0f+std::min(0.0f,pan);
                    out.repeatGain=edge*accents[static_cast<size_t>(cell)];
                }
            }
        }
        return out;
    }

    std::array<Capture,2> voices;
    ImpulseSettings config;
    double rate=48000,position=0,beatFrames=24000,increment=1.0/24000;
    int active=-1,old=-1,recording=-1,written=0,captureFrames=0,holdoff=0;
    unsigned captured=0;
    bool onsetArmed=true;
    float fast=0,slow=0,fastAmount=.004f,slowAmount=.001f,mixAmount=.001f,fadeStep=.001f,crossfade=1;
    float freezeMix=0,glitchMix=0,padMeter=0,glitchMeter=0;
};

}
