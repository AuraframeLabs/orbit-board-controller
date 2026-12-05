#ifndef ORBIT_SDL_INTERFACE_H
#define ORBIT_SDL_INTERFACE_H

// The subset of the SDL 2 public ABI used by Orbit Board. Target launchers
// load their installed SDL 2, including any device-specific renderer.
#include <stdint.h>

typedef struct SDL_Window SDL_Window;
typedef struct SDL_Renderer SDL_Renderer;
typedef struct _SDL_GameController SDL_GameController;
typedef struct SDL_RWops SDL_RWops;
typedef struct _SDL_AudioStream SDL_AudioStream;
typedef uint32_t SDL_AudioDeviceID;
typedef struct { int x, y, w, h; } SDL_Rect;
typedef struct {
    int freq;
    uint16_t format;
    uint8_t channels, silence;
    uint16_t samples, padding;
    uint32_t size;
    void (*callback)(void *, uint8_t *, int);
    void *userdata;
} SDL_AudioSpec;
typedef union {
    uint32_t type;
    struct { uint32_t type, timestamp, window; uint8_t state, repeat, pad[2]; int scancode, sym; } key;
    uint64_t alignment;
    uint8_t padding[56];
} SDL_Event;

enum {
    SDL_INIT_AUDIO = 0x10, SDL_INIT_VIDEO = 0x20, SDL_INIT_GAMECONTROLLER = 0x2000,
    SDL_QUIT = 0x100, SDL_KEYDOWN = 0x300, SDL_KEYUP = 0x301,
    SDL_WINDOW_FULLSCREEN_DESKTOP = 0x1001, SDL_WINDOWPOS_CENTERED = 0x2fff0000,
    SDL_RENDERER_ACCELERATED = 2, SDL_RENDERER_PRESENTVSYNC = 4,
    AUDIO_F32LSB = 0x8120, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE = 1,
    PAD_SOUTH = 0, PAD_EAST = 1, PAD_WEST = 2, PAD_NORTH = 3, PAD_SELECT = 4,
    PAD_START = 6, PAD_L3 = 7, PAD_R3 = 8, PAD_L1 = 9, PAD_R1 = 10, PAD_UP = 11, PAD_DOWN = 12,
    PAD_LEFT = 13, PAD_RIGHT = 14, AXIS_L2 = 4, AXIS_R2 = 5,
    KEY_UP = 1073741906, KEY_DOWN = 1073741905, KEY_LEFT = 1073741904, KEY_RIGHT = 1073741903
};

int SDL_Init(uint32_t);
void SDL_Quit(void);
const char *SDL_GetError(void);
const char *SDL_GetCurrentAudioDriver(void);
int SDL_SetHint(const char *, const char *);
SDL_Window *SDL_CreateWindow(const char *, int, int, int, int, uint32_t);
SDL_Renderer *SDL_CreateRenderer(SDL_Window *, int, uint32_t);
int SDL_RenderSetLogicalSize(SDL_Renderer *, int, int);
int SDL_SetRenderDrawColor(SDL_Renderer *, uint8_t, uint8_t, uint8_t, uint8_t);
int SDL_RenderClear(SDL_Renderer *);
int SDL_RenderFillRect(SDL_Renderer *, const SDL_Rect *);
int SDL_RenderFillRects(SDL_Renderer *, const SDL_Rect *, int);
int SDL_RenderDrawLine(SDL_Renderer *, int, int, int, int);
void SDL_RenderPresent(SDL_Renderer *);
void SDL_DestroyRenderer(SDL_Renderer *);
void SDL_DestroyWindow(SDL_Window *);
int SDL_ShowCursor(int);
int SDL_PollEvent(SDL_Event *);
int SDL_PushEvent(SDL_Event *);
void SDL_Delay(uint32_t);
uint32_t SDL_GetTicks(void);
int SDL_NumJoysticks(void);
int SDL_IsGameController(int);
SDL_GameController *SDL_GameControllerOpen(int);
const char *SDL_GameControllerName(SDL_GameController *);
void SDL_GameControllerClose(SDL_GameController *);
int SDL_GameControllerGetAttached(SDL_GameController *);
uint8_t SDL_GameControllerGetButton(SDL_GameController *, int);
int16_t SDL_GameControllerGetAxis(SDL_GameController *, int);
SDL_AudioDeviceID SDL_OpenAudioDevice(const char *, int, const SDL_AudioSpec *, SDL_AudioSpec *, int);
void SDL_CloseAudioDevice(SDL_AudioDeviceID);
void SDL_PauseAudioDevice(SDL_AudioDeviceID, int);
void SDL_LockAudioDevice(SDL_AudioDeviceID);
void SDL_UnlockAudioDevice(SDL_AudioDeviceID);
SDL_RWops *SDL_RWFromFile(const char *, const char *);
SDL_AudioSpec *SDL_LoadWAV_RW(SDL_RWops *, int, SDL_AudioSpec *, uint8_t **, uint32_t *);
void SDL_FreeWAV(uint8_t *);
SDL_AudioStream *SDL_NewAudioStream(uint16_t, uint8_t, int, uint16_t, uint8_t, int);
void SDL_FreeAudioStream(SDL_AudioStream *);
int SDL_AudioStreamPut(SDL_AudioStream *, const void *, int);
int SDL_AudioStreamGet(SDL_AudioStream *, void *, int);
int SDL_AudioStreamFlush(SDL_AudioStream *);
int SDL_AudioStreamAvailable(SDL_AudioStream *);
#endif
