#pragma once

#include "PerformanceRack.h"
#include "PerformanceProtocol.h"

namespace orbit {

struct LoopFlip {
    int buttons = 0, bank = 0, chapter = 0;
    RackControls rack;
};

// Four bars per variation. Each decision lands on the sixteenth-note grid.
inline LoopFlip loopFlipAt(double beat)
{
    LoopFlip flip;
    const auto steps = static_cast<int>(std::floor(beat * 4.0 + 1.0e-8))
        % (5 * 4 * 16);
    const int wrapped = (steps + 5 * 4 * 16) % (5 * 4 * 16);
    const int bar = wrapped / 16;
    const int step = wrapped % 16;
    const int phraseBar = bar % 4;
    flip.chapter = bar / 4;
    flip.rack.answerEighths = 1;
    flip.rack.bass = false;
    switch (flip.chapter) {
    case 0:
        // Half-time turns the opening beat into a call. A phrase flip replies.
        flip.rack.half = step < (phraseBar % 2 == 0 ? 7 : 9);
        flip.bank = phraseBar % 2 ? 0 : 1;
        if (step >= (phraseBar % 2 == 0 ? 8 : 10) && step < 14)
            flip.buttons |= ORBIT_PHRASE;
        flip.rack.answer = true;
        if (step >= 13 && step < 15) flip.buttons |= ORBIT_ECHO;
        break;
    case 1:
        // Repeat and reverse across more of the bar, with a gap for echoes.
        flip.bank = phraseBar % 2 ? 3 : 1;
        if (step < 4 || (step >= 6 && step < 13)) flip.buttons |= ORBIT_PHRASE;
        if (step >= 13 || step == 5) flip.buttons |= ORBIT_ECHO;
        flip.rack.answer = true;
        if (phraseBar % 2 && step >= 14) flip.buttons |= ORBIT_CHOP;
        break;
    case 2:
        // Use short captures as distinct rhythmic hits, then scan the freeze.
        if (step < 4 || (step >= 11 && step < 14)) flip.buttons |= ORBIT_CHOP;
        flip.rack.freeze = step >= 4 && step < (phraseBar % 2 ? 12 : 10);
        flip.rack.scan = std::clamp((step - 7) * .19f,-1.0f,1.0f);
        flip.rack.spread = phraseBar % 2 ? .53f : -.36f;
        if (step >= 13) flip.buttons |= ORBIT_ECHO;
        if (phraseBar % 2) flip.rack.smear = .25f;
        break;
    case 3:
        // Leave deliberate holes to let the same loop sit in a new pocket.
        flip.rack.rhythm = phraseBar % 2 ? 0x9525 : 0xa559;
        flip.bank = 3;
        if (step >= 9 && step < 14) flip.buttons |= ORBIT_PHRASE;
        if (step == 2 || step == 8) flip.buttons |= ORBIT_ECHO;
        break;
    case 4:
        // Recap the half-time call and fill the last beat with a short break.
        flip.rack.half = step < 5 || (phraseBar == 3 && step >= 13);
        flip.bank = phraseBar % 2 ? 3 : 0;
        if (step >= 6 && step < 11) flip.buttons |= ORBIT_PHRASE;
        if (step >= 11 && step < 14) flip.buttons |= ORBIT_CHOP;
        flip.rack.answer = true;
        if (step >= 10) flip.buttons |= ORBIT_ECHO;
        flip.rack.smear = phraseBar % 2 ? .20f : 0.0f;
        break;
    }
    flip.rack.phrase = (flip.buttons & ORBIT_PHRASE) != 0;
    if (flip.rack.freeze) flip.buttons |= ORBIT_FREEZE;
    if (flip.rack.half) flip.buttons |= ORBIT_HALF;
    return flip;
}

}
