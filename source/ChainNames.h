#ifndef ORBIT_CHAIN_NAMES_H
#define ORBIT_CHAIN_NAMES_H

enum OrbitChainEffect {
    CHAIN_OFF=0, CHAIN_TAPE, CHAIN_TUBE, CHAIN_SOFT_CLIP, CHAIN_FOLDBACK, CHAIN_LOWPASS,
    CHAIN_HIGHPASS, CHAIN_BANDPASS, CHAIN_COMB, CHAIN_CHORUS, CHAIN_FLANGER, CHAIN_PHASER,
    CHAIN_TREMOLO, CHAIN_PAN, CHAIN_HALF, CHAIN_REVERSE, CHAIN_STUTTER, CHAIN_RATCHET,
    CHAIN_GRAIN_CLOUD, CHAIN_GRAIN_FREEZE, CHAIN_GRAIN_STRETCH, CHAIN_SPECTRAL,
    CHAIN_DIGITAL, CHAIN_TAPE_ECHO, CHAIN_BUCKET, CHAIN_DIFFUSE, CHAIN_PINGPONG,
    CHAIN_ROOM, CHAIN_PLATE, CHAIN_SPRING, CHAIN_HALL, CHAIN_REVERSE_VERB, CHAIN_GATED,
    CHAIN_EFFECT_COUNT
};

static const char* const orbit_chain_effects[] = {
    "Off", "Tape Drive", "Tube Drive", "Soft Clip", "Foldback", "Low-pass", "High-pass",
    "Band-pass", "Comb", "Chorus", "Flanger", "Phaser", "Tremolo", "Auto-pan",
    "Half-time", "Reverse Slices", "Stutter", "Ratchet",
    "Grain Cloud", "Grain Freeze", "Grain Stretch", "Spectral Smear",
    "Digital Delay", "Tape Echo", "Bucket Brigade", "Diffuse Delay", "Ping Pong",
    "Room", "Plate", "Spring", "Hall", "Reverse Verb", "Gated Verb"
};

enum { ORBIT_CHAIN_PRESETS = 8, ORBIT_CHAIN_ROLL = 9, ORBIT_CHAIN_CUSTOM = 10, ORBIT_CHAIN_LOOP_FLIP = 11, ORBIT_CHAIN_MEMORY_SWELL = 12,
       ORBIT_CHAIN_MEMORY_CUT = 13, ORBIT_CHAIN_MEMORY_DUET = 14, ORBIT_CHAIN_GLASS_MEMORY = 15, ORBIT_CHAIN_MAX_SEED = 65535 };
static const char* const orbit_chain_presets[] = {
    "Legacy motion", "Smoke Signal", "Night Service", "Crushed Velvet", "Prayer Room",
    "Glass Corridor", "Frozen Circuit", "Underpass", "Low Gravity", "Randomized", "Custom chain", "Loop Flip", "Memory Swell", "Memory Cuts", "Memory Duet", "Glass Memory"
};
#endif
