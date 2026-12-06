#define _POSIX_C_SOURCE 200809L
#include "sdl_interface.h"
#include "glyphs.h"
#include "../source/PerformanceProtocol.h"
#include "../source/Banks.h"
#include "../source/MotionNames.h"
#include "../source/ChainNames.h"
#include <math.h>
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum { WIDTH = 1024, HEIGHT = 768, NET_INTERVAL = 35, ACK_TIMEOUT = 500 };
enum { KEY_OK=32, KEY_BACK=64, KEY_SETUP=128, KEY_UPBIT=256, KEY_DOWNBIT=512,
       KEY_LEFTBIT=1024, KEY_RIGHTBIT=2048, KEY_TAP=4096, KEY_SCENE=8192, KEY_CLEAR=16384, KEY_AUTO=32768 };

typedef struct {
    int values[10];
    int fd, config, cursor, has_ack, bank, bank_counter, sent_counter;
    uint32_t code, session, last_tx, last_ack;
    uint16_t seq, ack_seq;
    int sent;
    OrbitPerformance previous_input, input;
    uint16_t rhythm;
    uint8_t options, motion, phase, stereo;
    uint8_t chain, chain_effects[3];
    int effects_page;
    char ip[16];
    char error[128];
} Connection;

static void close_link(Connection *c)
{
    if (c->fd < 0) return;
    OrbitPacket packet = {c->session, c->code, ++c->seq, ORBIT_STATE, 0, (uint8_t)(ORBIT_BANK_META | c->bank_counter)};
    uint8_t data[ORBIT_PERFORMANCE_PACKET];
    OrbitPerformance release = c->input;
    release.flags = 0;
    memset(release.axes, 0, sizeof release.axes);
    orbit_encode(data, &packet);
    orbit_encode_performance(data, &release);
    send(c->fd, data, sizeof data, MSG_DONTWAIT);
    close(c->fd);
    c->fd = -1;
    c->has_ack = 0;
}

static void pack_config(Connection *c)
{
    snprintf(c->ip, sizeof c->ip, "%d.%d.%d.%d", c->values[0] & 255, c->values[1] & 255,
             c->values[2] & 255, c->values[3] & 255);
    c->code = 0;
    for (int i=4; i<10; i++) c->code = c->code * 10 + (uint32_t)c->values[i];
}

static int load_config(Connection *c)
{
    FILE *file = fopen("controller.cfg", "r");
    if (!file) return 0;
    char ip[32];
    unsigned code = 0;
    int ok = fscanf(file, "%31s %u", ip, &code) == 2;
    fclose(file);
    struct in_addr address;
    if (!ok || code < 100000 || code > 999999 || inet_pton(AF_INET, ip, &address) != 1) return 0;
    uint32_t host = ntohl(address.s_addr);
    for (int i=0; i<4; i++) c->values[i] = (int)((host >> (24-i*8)) & 255);
    for (int i=9; i>=4; i--) {
        c->values[i] = (int)(code % 10);
        code /= 10;
    }
    return 1;
}

static void start_link(Connection *c, int save)
{
    close_link(c);
    pack_config(c);
    c->error[0] = '\0';
    if (c->values[0] == 0 || c->values[0] >= 224 || c->code < 100000) {
        snprintf(c->error, sizeof c->error, "Enter the PC IPv4 address and six-digit pair code.");
        return;
    }
    if (save) {
        FILE *file = fopen("controller.tmp", "w");
        int ok = 0;
        if (file) {
            ok = fprintf(file, "%s\n%u\n", c->ip, c->code) > 0;
            if (fclose(file) != 0) ok = 0;
            if (ok) ok = rename("controller.tmp", "controller.cfg") == 0;
            if (!ok) remove("controller.tmp");
        }
        if (!ok) {
            snprintf(c->error, sizeof c->error, "Could not save controller.cfg. Check the SD card.");
            return;
        }
    }
    struct sockaddr_in target = {.sin_family = AF_INET, .sin_port = htons(ORBIT_PORT)};
    inet_pton(AF_INET, c->ip, &target.sin_addr);
    c->fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (c->fd < 0 || connect(c->fd, (const struct sockaddr *)&target, sizeof target) != 0) {
        int error = errno;
        if (c->fd >= 0) close(c->fd);
        c->fd = -1;
        snprintf(c->error, sizeof c->error, "Network: %.100s", strerror(error));
        return;
    }
    // A new source port and a new session identify every reconnect.
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    c->session = (uint32_t)time.tv_nsec ^ (uint32_t)time.tv_sec ^ ((uint32_t)getpid() << 16);
    if (!c->session) c->session = 1;
    c->seq = 0;
    c->sent = -1;
    c->bank_counter = 0;
    c->sent_counter = -1;
    memset(&c->input, 0, sizeof c->input);
    memset(&c->previous_input, 0, sizeof c->previous_input);
    c->rhythm = 0;
    c->options = c->motion = c->phase = c->stereo = c->chain = 0;
    memset(c->chain_effects,0,sizeof c->chain_effects);
    c->config = 0;
}

static int linked(const Connection *c, uint32_t now)
{
    return c->has_ack && now - c->last_ack <= ACK_TIMEOUT;
}

static void exchange(Connection *c, int held, uint32_t now)
{
    if (c->fd < 0) return;
    uint8_t data[ORBIT_PERFORMANCE_PACKET + 1];
    const int controls_changed = held != c->sent || c->bank_counter != c->sent_counter
        || c->input.flags != c->previous_input.flags
        || memcmp(c->input.actions, c->previous_input.actions, sizeof c->input.actions) != 0;
    const int axes_changed = memcmp(c->input.axes, c->previous_input.axes, sizeof c->input.axes) != 0;
    if (controls_changed || (axes_changed && now - c->last_tx >= 11) || now - c->last_tx >= NET_INTERVAL) {
        OrbitPacket packet = {c->session, c->code, ++c->seq, ORBIT_STATE, (uint8_t)held, (uint8_t)(ORBIT_BANK_META | c->bank_counter)};
        orbit_encode(data, &packet);
        orbit_encode_performance(data, &c->input);
        send(c->fd, data, ORBIT_PERFORMANCE_PACKET, MSG_DONTWAIT);
        c->last_tx = now;
        c->sent = held;
        c->sent_counter = c->bank_counter;
        c->previous_input = c->input;
    }
    for (int i=0; i<16; i++) {
        int bytes = (int)recv(c->fd, data, sizeof data, MSG_DONTWAIT);
        if (bytes < 0) break;
        OrbitPacket packet;
        OrbitPerformance reply;
        if (!orbit_decode_performance(&reply, data, bytes, ORBIT_ACK)
            || !orbit_decode(&packet, data, ORBIT_PACKET) || packet.kind != ORBIT_ACK
            || packet.session != c->session || packet.code != c->code) continue;
        const uint16_t distance = (uint16_t)(packet.sequence - c->ack_seq);
        if (linked(c, now) && (distance == 0 || distance > 32767)) continue;
        c->ack_seq = packet.sequence;
        c->has_ack = 1;
        c->last_ack = now;
        c->options = reply.flags;
        c->motion = reply.actions[2];
        c->phase = reply.actions[3];
        c->stereo = reply.actions[4];
        c->chain = reply.actions[5];
        memcpy(c->chain_effects,reply.actions+6,sizeof c->chain_effects);
        c->rhythm = (uint16_t)((unsigned)reply.actions[0] << 8 | reply.actions[1]);
        if (packet.bank & ORBIT_BANK_META) c->bank = packet.bank & ORBIT_BANK_MASK;
    }
}

static unsigned keyboard(int key)
{
    switch (key) {
        case 'q': return ORBIT_CHOP;
        case 'w': return ORBIT_PHRASE;
        case 'e': return ORBIT_ECHO;
        case 'r': return ORBIT_HALF;
        case 't': return ORBIT_FREEZE;
        case 'x': return KEY_TAP;
        case 'v': return KEY_SCENE;
        case 'z': return KEY_CLEAR;
        case ' ': return KEY_OK;
        case 'p': return KEY_AUTO;
        case 27: return KEY_BACK;
        case 'c': return KEY_SETUP;
        case KEY_UP: return KEY_UPBIT;
        case KEY_DOWN: return KEY_DOWNBIT;
        case KEY_LEFT: return KEY_LEFTBIT;
        case KEY_RIGHT: return KEY_RIGHTBIT;
        default: return 0;
    }
}

static unsigned controls(SDL_GameController **pad, unsigned *keys, int *running, int8_t *axes)
{
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_QUIT) *running = 0;
        if (event.type == SDL_KEYDOWN) *keys |= keyboard(event.key.sym);
        if (event.type == SDL_KEYUP) *keys &= ~keyboard(event.key.sym);
    }
    if (*pad && !SDL_GameControllerGetAttached(*pad)) {
        SDL_GameControllerClose(*pad);
        *pad = NULL;
    }
    for (int i=0; !*pad && i<SDL_NumJoysticks(); i++) {
        if (SDL_IsGameController(i)) *pad = SDL_GameControllerOpen(i);
    }
    memset(axes, 0, 4);
    if (!*pad) return *keys;
    const int dead_zone = 4200;
    for (int i=0; i<4; ++i) {
        const int value = SDL_GameControllerGetAxis(*pad, i);
        const int magnitude = abs(value);
        const int result = magnitude > dead_zone ? (magnitude - dead_zone) * 127 / (32768-dead_zone) : 0;
        const int direction = value < 0 ? -1 : 1;
        axes[i] = (int8_t)(result * direction * ((i & 1) ? -1 : 1));
    }
    unsigned result = *keys;
    static const unsigned buttons[] = {
        [PAD_SOUTH] = KEY_BACK, [PAD_EAST] = KEY_OK, [PAD_WEST] = ORBIT_ECHO,
        [PAD_L1] = ORBIT_CHOP, [PAD_R1] = ORBIT_PHRASE, [PAD_SELECT] = KEY_SETUP,
        [PAD_NORTH] = KEY_TAP, [PAD_L3] = KEY_SCENE, [PAD_R3] = KEY_CLEAR,
        [PAD_START] = KEY_AUTO, [PAD_UP] = KEY_UPBIT, [PAD_DOWN] = KEY_DOWNBIT,
        [PAD_LEFT] = KEY_LEFTBIT, [PAD_RIGHT] = KEY_RIGHTBIT
    };
    for (int i=0; i<(int)(sizeof buttons / sizeof buttons[0]); i++) {
        if (buttons[i] && SDL_GameControllerGetButton(*pad, i)) result |= buttons[i];
    }
    if (SDL_GameControllerGetAxis(*pad, AXIS_L2) > 9000) result |= ORBIT_HALF;
    if (SDL_GameControllerGetAxis(*pad, AXIS_R2) > 9000) result |= ORBIT_FREEZE;
    return result;
}

static void color(SDL_Renderer *r, unsigned rgb)
{
    SDL_SetRenderDrawColor(r, (uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb, 255);
}

static void box(SDL_Renderer *r, int x, int y, int w, int h, unsigned rgb)
{
    color(r, rgb);
    const SDL_Rect bounds = {x,y,w,h};
    SDL_RenderFillRect(r, &bounds);
}

static void label(SDL_Renderer *r, int x, int y, int scale, unsigned rgb, const char *s)
{
    color(r, rgb);
    SDL_Rect pixels[256];
    int used = 0;
    for (; *s && x + 8 * scale <= WIDTH-22; s++, x += 8 * scale) {
        unsigned ch = (unsigned char)*s;
        if (ch < 32 || ch > 126) ch = '?';
        for (int row=0; row<14; row++) {
            unsigned bits = glyphs[ch-32][row];
            for (int col=0; bits; bits >>= 1, col++) {
                if (!(bits & 1)) continue;
                pixels[used++] = (SDL_Rect){x+col*scale,y+row*scale,scale,scale};
                if (used == 256) {
                    SDL_RenderFillRects(r, pixels, used);
                    used = 0;
                }
            }
        }
    }
    if (used) SDL_RenderFillRects(r, pixels, used);
}

static void stick(SDL_Renderer *r, int x, int y, int sx, int sy, const char *name,
                  const char *horizontal, const char *vertical, unsigned tone)
{
    box(r,x,y,240,199,0x151b33);
    box(r,x,y,240,1,0x495573);
    label(r,x+11,y+12,2,tone,name);
    box(r,x+12,y+43,216,99,0x101528);
    for (int i=0; i<=6; ++i) box(r,x+12+i*36,y+43,1,99,i==3?0x42506c:0x25304a);
    for (int i=0; i<=4; ++i) box(r,x+12,y+43+i*24,216,1,i==2?0x42506c:0x25304a);
    const int xp = x+120+sx*94/127, yp = y+91-sy*40/127;
    box(r,xp-12,yp,25,1,tone);
    box(r,xp,yp-12,1,25,tone);
    box(r,xp-4,yp-4,9,9,tone);
    box(r,xp-2,yp-2,5,5,0x12172d);
    label(r,x+12,y+150,2,0xa8b5d4,horizontal);
    label(r,x+12,y+174,2,0xa8b5d4,vertical);
}

static void trace(SDL_Renderer *r, int x, int y, int radius, double phase, unsigned tone)
{
    const double tau = 6.283185307179586;
    int last_x = x + radius, last_y = y;
    color(r,0x39425d);
    for (int i=1; i<=56; ++i) {
        const double a = i * tau / 56.0;
        const int next_x = x + (int)(radius * cos(a));
        const int next_y = y + (int)(radius * .42 * sin(a));
        SDL_RenderDrawLine(r,last_x,last_y,next_x,next_y);
        last_x = next_x; last_y = next_y;
    }
    for (int i=0; i<13; ++i) {
        const double a = phase * tau - i * .093;
        const int dot = i == 0 ? 7 : 3;
        box(r,x+(int)(radius*cos(a))-dot/2,y+(int)(radius*.42*sin(a))-dot/2,dot,dot,
            i < 4 ? tone : 0x535a83);
    }
}

static void planet(SDL_Renderer *r, int x, int y, int on, double phase)
{
    const int radius = 32;
    const double rotation = phase * 6.283185307179586;
    for (int row=-radius; row<=radius; ++row) {
        const double v = row/(double)radius;
        const int span = (int)(radius*sqrt(fmax(0.0,1.0-v*v)));
        for (int col=-span; col<=span; col+=2) {
            const double u = col/(double)radius;
            const double z = sqrt(fmax(0.0,1.0-u*u-v*v));
            const double light = fmax(0.0,.66*z-.47*u-.58*v);
            const double path = atan2(u,z) + rotation;
            const double dust = .5+.5*sin(18.0*v+2.5*sin(path*3.0)+1.2*cos(path*5.0));
            const double rim = (1.0-z)*(1.0-z) * fmax(0.0,.44-u-v*.5);
            const unsigned red = (unsigned)(24+light*(on?98:52)+dust*18.0+rim*38.0);
            const unsigned green = (unsigned)(27+light*(on?88:49)+dust*9.0+rim*61.0);
            const unsigned blue = (unsigned)(53+light*(on?137:71)+dust*28.0+rim*52.0);
            box(r,x+col,y+row,col==span?1:2,1,(red<<16)|(green<<8)|blue);
        }
    }
}

static void motion_deck(SDL_Renderer *r, const Connection *c, uint32_t now, int link_active)
{
    const unsigned violet=0xc1a6ff, cyan=0x76e8ff, white=0xe5edff;
    const int enabled = link_active && (c->options & ORBIT_STATUS_MOTION);
    const int auto_on = link_active && (c->options & ORBIT_STATUS_AUTOPILOT);
    box(r,293,271,438,318,0x0c1020);
    box(r,293,271,438,2,0x4f4a75);
    box(r,304,315,416,159,0x12172d);
    for (int i=0; i<38; ++i) {
        const int x=314+(i*181+i*i*11)%395, y=322+(i*73+i*i*3)%143;
        box(r,x,y,i%7==0?2:1,1,i%7==0?0x656287:0x303850);
    }
    label(r,309,285,2,white,"MOTION RACK");
    label(r,524,285,2,auto_on?cyan:0x9aabcf,auto_on?"AUTOPILOT ON":"AUTOPILOT OFF");
    double phase = enabled ? c->phase/255.0 : (now%7200)/7200.0;
    double stereo = (enabled ? c->stereo/254.0 : .5);
    trace(r,512,393,157,phase,enabled?cyan:0x595d84);
    trace(r,512,393,120,.17-phase*.8,enabled?violet:0x53567c);
    trace(r,512,393,81,.62+phase+stereo*.11,enabled?0xf1b482:0x4a5072);
    planet(r,512,393,enabled,phase);
    const unsigned preset = c->chain & 127u;
    const unsigned lane = c->motion & 7u;
    const unsigned scene = c->motion >> 3;
    label(r,310,488,3,enabled?cyan:white,preset && preset <= ORBIT_CHAIN_GLASS_MEMORY ? orbit_chain_presets[preset] : enabled && lane<ORBIT_MOTION_COUNT ? orbit_motion_names[lane] : "Standby");
    label(r,312,529,2,0xacb9d6,preset ? (c->chain & 128u ? "Queued" : "Start+Y  Effects") : link_active && scene<ORBIT_SCENE_COUNT ? orbit_scene_names[scene] : "Waiting for FL");
    box(r,312,569,185,3,0x313b59);
    box(r,527,569,185,3,0x313b59);
    if (enabled) {
        box(r,312+(int)(phase*179),565,6,11,cyan);
        box(r,527+(int)(stereo*179),565,6,11,violet);
    }
}

static void draw_effects(SDL_Renderer *r,const Connection *c,uint32_t now)
{
    const unsigned ink=0xf3efff, soft=0xc4b7da, cyan=0x6ce3ff, amber=0xf4bc8a;
    const unsigned preset=c->chain & 127u;
    const int pending=(c->chain & 128u)!=0;
    box(r,37,119,948,2,0x535675);
    label(r,40,145,2,soft,"EFFECTS PRESET");
    label(r,40,178,3,ink,preset<=ORBIT_CHAIN_GLASS_MEMORY ? orbit_chain_presets[preset] : "Legacy motion");
    if (pending) label(r,528,149,2,amber,"QUEUED FOR BAR LINE");
    else if (linked(c,now) && (c->options & ORBIT_STATUS_AUTOPILOT))
        label(r,654,149,2,cyan,"AUTOPILOT ON");
    else label(r,654,149,2,soft,"AUTOPILOT OFF");
    if (preset>=ORBIT_CHAIN_MEMORY_SWELL && preset<=ORBIT_CHAIN_GLASS_MEMORY) {
        const int values[]={c->phase,c->stereo};
        const char* name[]={"FREEZE","GLITCH"};
        const unsigned tones[]={cyan,0xc1a6ff};
        for (int i=0;i<2;++i) {
            const int x=37+485*i;
            box(r,x,244,463,222,0x14182e);
            box(r,x,244,463,2,tones[i]);
            label(r,x+17,265,3,tones[i],name[i]);
            trace(r,x+231,361,133,values[i]/255.0+(double)(now%3000)/3000.0,tones[i]);
            box(r,x+17,435,427,4,0x374467);
            box(r,x+17,433,427*values[i]/255,8,tones[i]);
        }
        if (!pending && (c->options & ORBIT_STATUS_MOTION) && preset!=ORBIT_CHAIN_GLASS_MEMORY)
            label(r,40,473,2,amber,"CAPTURING");
    } else
    for (int i=0;i<3;++i) {
        const int x=37+i*323;
        const unsigned id=c->chain_effects[i]<CHAIN_EFFECT_COUNT ? c->chain_effects[i] : 0;
        box(r,x,244,302,222,0x14182e);
        box(r,x,244,302,2,pending ? amber : 0x585785);
        const char* slots[]={"SLOT A","SLOT B","SLOT C"};
        label(r,x+16,260,2,soft,slots[i]);
        trace(r,x+151,352,94,(c->phase/255.0)+(double)i/3.0,pending ? amber : cyan);
        label(r,x+16,419,2,id ? ink : soft,orbit_chain_effects[id]);
    }
    box(r,37,503,948,104,0x151a31);
    label(r,53,522,2,cyan,"START+X   RANDOMIZE");
    label(r,53,566,2,soft,"START+LEFT/RIGHT   PRESETS");
    label(r,577,522,2,soft,"START   AUTOPILOT");
    label(r,577,566,2,soft,"START+Y  PERFORMANCE");
    label(r,39,704,2,soft,"SELECT Setup    A Reconnect    B Exit");
}

static void draw(SDL_Renderer *r, const Connection *c, unsigned held, uint32_t now)
{
    const unsigned white=0xf3efff, soft=0xc4b7da, teal=0x6ce3ff, orange=0xf4bc8a;
    color(r,0x0d0c20);
    SDL_RenderClear(r);
    for (int band=0; band<30; ++band) {
        int red=30-band/2, green=20-band/3, blue=55-band;
        box(r,0,band*26,WIDTH,26,(unsigned)((red<<16)|(green<<8)|blue));
    }
    for (int i=0; i<105; ++i) {
        int x=(i*307+i*i*13)%WIDTH;
        int y=(i*109+i*i*17)%HEIGHT;
        unsigned star=i%11==0?0x9382b5:i%3==0?0x514269:0x3c3155;
        box(r,x,y,i%11==0?2:1,i%11==0?2:1,star);
    }
    label(r,37,26,4,white,"ORBIT BOARD");
    label(r,40,83,2,soft,"AURAFRAME LABS");
    if (c->config) {
        label(r,46,184,2,soft,"PC IPv4 address");
        for (int i=0; i<10; ++i) {
            int x = i<4 ? 46+238*i : 46+156*(i-4);
            int y = i<4 ? 230 : 440;
            char digits[12];
            snprintf(digits,sizeof digits,"%d",c->values[i]);
            box(r,x,y,i<4?210:134,95,i==c->cursor?0x44345f:0x241d3d);
            label(r,x+26,y+19,4,i==c->cursor?orange:white,digits);
        }
        label(r,46,391,2,soft,"Pair code from Orbit Board FX");
        label(r,46,600,2,soft,"Left/right Field    Up/down Value    Hold to repeat");
        label(r,46,646,2,white,"A Save and connect    B Exit");
    } else {
        const int active = linked(c,now);
        label(r,654,43,2,active?teal:orange,active?"CONNECTED":"WAITING FOR PLUGIN");
        label(r,654,73,2,soft,c->ip);
        if (c->effects_page) {
            draw_effects(r,c,now);
            if (c->error[0]) label(r,46,742,2,orange,c->error);
            SDL_RenderPresent(r);
            return;
        }
        box(r,37,119,948,2,0x535675);
        const char *names[]={"CHOP","PHRASE","ECHO","HALF TIME","FREEZE"};
        const char *buttons[]={"L1","R1","Y","L2","R2"};
        for (int i=0; i<5; i++) {
            int x=37+i*191;
            int on = (held&(1u<<i))!=0;
            box(r,x,141,183,78,on?0x253c55:0x171c34);
            box(r,x,141,183,2,on?teal:0x474b6b);
            label(r,x+11,150,2,on?teal:soft,buttons[i]);
            label(r,x+11,185,2,white,names[i]);
        }
        char bank[48];
        snprintf(bank,sizeof bank,"PHRASE  %s",orbit_bank_names[c->bank]);
        label(r,40,234,2,teal,bank);
        label(r,650,234,2,soft,"D-PAD LEFT / RIGHT");
        stick(r,37,271,c->input.axes[0],c->input.axes[1],"LEFT STICK","X  Scene","Y  Smear",teal);
        stick(r,745,271,c->input.axes[2],c->input.axes[3],"RIGHT STICK",
              held&ORBIT_FREEZE?"X  Grain scan":"X  Bend",
              held&ORBIT_FREEZE?"Y  Spread":"Y  Slew",orange);
        motion_deck(r,c,now,active);
        const unsigned wave = c->options;
        label(r,40,489,2,wave & ORBIT_OPTION_SCENE?teal:soft,"L3 Scene");
        label(r,40,531,2,wave & ORBIT_OPTION_ANSWER?teal:soft,"UP Answer");
        label(r,748,489,2,wave & ORBIT_OPTION_BASS?teal:soft,"DOWN Bass");
        label(r,748,531,2,soft,"START Auto");
        label(r,748,565,2,soft,"START+Y FX");
        label(r,40,610,2,white,"RHYTHM IMPRINT");
        label(r,532,610,2,soft,"X Tap step    R3 Clear");
        for (int i=0; i<16; ++i) {
            int x=37+i*59;
            int on=(c->rhythm&(1u<<i))!=0;
            box(r,x,644,54,32,on?0x424e7d:i%4==0?0x343451:0x202740);
            if (on) box(r,x,644,54,2,teal);
        }
        label(r,40,710,2,soft,"SELECT Setup    A Reconnect    B Exit");
    }
    if (c->error[0]) label(r,46,742,2,orange,c->error);
    SDL_RenderPresent(r);
}

int main(int argc, char **argv)
{
    int handheld = argc > 1 && strcmp(argv[1], "--handheld") == 0;
    int smoke = argc > 1 && strcmp(argv[1], "--smoke") == 0;
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr,"SDL: %s\n",SDL_GetError());
        return 1;
    }
    SDL_Window *window = SDL_CreateWindow("Orbit Board Controller", SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED, WIDTH, HEIGHT, handheld ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    SDL_Renderer *renderer = window ? SDL_CreateRenderer(window,-1,SDL_RENDERER_ACCELERATED) : NULL;
    if (!renderer && window) renderer = SDL_CreateRenderer(window,-1,0);
    if (!renderer) {
        fprintf(stderr,"Video: %s\n",SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_RenderSetLogicalSize(renderer,WIDTH,HEIGHT);
    SDL_ShowCursor(0);
    Connection c = {.values={192,168,1,100,1,0,0,0,0,0},.fd=-1,.config=1};
    if (load_config(&c)) start_link(&c,0);
    SDL_GameController *pad = NULL;
    uint32_t now = SDL_GetTicks(), began = now, next_draw = now, next_repeat = now;
    unsigned previous = 0, keys = 0;
    int running = 1, tested = 0, start_modified = 0;
    while (running) {
        now = SDL_GetTicks();
        int8_t axes[4];
        unsigned held = controls(&pad,&keys,&running,axes);
        if (!running) break;
        if (smoke) {
            uint32_t elapsed = now - began;
            if (elapsed >= 200 && elapsed < 400) held |= ORBIT_CHOP;
            if (elapsed >= 400 && elapsed < 600) held |= ORBIT_PHRASE;
            if ((elapsed >= 270 && elapsed < 320) || (elapsed >= 440 && elapsed < 490) ||
                (elapsed >= 540 && elapsed < 590)) held |= KEY_RIGHTBIT;
            if (elapsed >= 600 && elapsed < 800) held |= ORBIT_ECHO;
            if (elapsed >= 230 && elapsed < 290) held |= KEY_SCENE;
            if (elapsed >= 340 && elapsed < 380) held |= KEY_TAP;
            if (elapsed >= 420 && elapsed < 520) { axes[2] = -101; axes[3] = 80; }
            if (elapsed >= 610 && elapsed < 670) held |= KEY_UPBIT | ORBIT_HALF;
            if (elapsed >= 700 && elapsed < 760) held |= KEY_DOWNBIT | ORBIT_FREEZE;
            if (elapsed >= 700 && elapsed < 820) { axes[0] = 93; axes[1] = 125; }
            if (elapsed >= 900 && elapsed < 950) held |= KEY_CLEAR;
            if (elapsed >= 960 && elapsed < 1020) held |= KEY_AUTO;
            if (elapsed >= 1040 && elapsed < 1180) held |= KEY_AUTO;
            if (elapsed >= 1055 && elapsed < 1080) held |= KEY_TAP;
            if (elapsed >= 1085 && elapsed < 1110) held |= KEY_LEFTBIT;
            if (elapsed >= 1115 && elapsed < 1140) held |= KEY_RIGHTBIT;
            if (elapsed >= 1145 && elapsed < 1170) held |= ORBIT_ECHO;
            if (elapsed >= 1250) { tested = linked(&c,now); break; }
        }
        unsigned press = held & ~previous;
        const unsigned release = previous & ~held;
        previous = held;
        if (press & KEY_BACK) break;
        if (press & KEY_SETUP) {
            if (c.config) {
                if (load_config(&c)) start_link(&c,0);
            } else {
                close_link(&c);
                c.config = 1;
                c.error[0] = '\0';
            }
        }
        if (c.config) {
            if (press & KEY_LEFTBIT) c.cursor = (c.cursor+9)%10;
            if (press & KEY_RIGHTBIT) c.cursor = (c.cursor+1)%10;
            if (press & (KEY_UPBIT|KEY_DOWNBIT)) next_repeat = now+350;
            int delta = (press & KEY_UPBIT) ? 1 : (press & KEY_DOWNBIT) ? -1 : 0;
            if (!delta && (int32_t)(now-next_repeat)>=0) {
                if (held & KEY_UPBIT) delta = 1;
                if (held & KEY_DOWNBIT) delta = -1;
                if (delta) next_repeat = now+58;
            }
            if (delta) {
                const int range = c.cursor<4 ? 256 : 10;
                c.values[c.cursor] = (c.values[c.cursor]+range+delta)%range;
            }
        }
        if ((press & KEY_OK) || (c.config && (press & KEY_AUTO))) start_link(&c,c.config);
        if (!c.config) {
            if (press & KEY_AUTO) start_modified = 0;
            if (held & KEY_AUTO) {
                const unsigned chord = press & (KEY_LEFTBIT|KEY_RIGHTBIT|KEY_TAP|ORBIT_ECHO);
                if (chord) start_modified = 1;
                if (chord & ORBIT_ECHO) c.effects_page = !c.effects_page;
                if (linked(&c,now)) {
                    if (chord & KEY_TAP) ++c.input.actions[ORBIT_CHAIN_RANDOM];
                    if (chord & KEY_LEFTBIT) ++c.input.actions[ORBIT_CHAIN_PREV];
                    if (chord & KEY_RIGHTBIT) ++c.input.actions[ORBIT_CHAIN_NEXT];
                }
                held &= ~ORBIT_ECHO;
                press &= ~(KEY_LEFTBIT|KEY_RIGHTBIT|KEY_TAP);
            }
            if (linked(&c, now)) {
                if (press & KEY_LEFTBIT) c.bank_counter = (c.bank_counter + 3) & ORBIT_BANK_MASK;
                if (press & KEY_RIGHTBIT) c.bank_counter = (c.bank_counter + 1) & ORBIT_BANK_MASK;
                if (press & KEY_TAP) ++c.input.actions[ORBIT_TAP];
                if (press & KEY_CLEAR) ++c.input.actions[ORBIT_CLEAR];
                if (press & KEY_UPBIT) ++c.input.actions[ORBIT_ANSWER];
                if (press & KEY_DOWNBIT) ++c.input.actions[ORBIT_BASS];
                if ((release & KEY_AUTO) && !start_modified) ++c.input.actions[ORBIT_AUTOPILOT];
                if (press & KEY_SCENE) ++c.input.actions[ORBIT_SCENE];
            }
            c.input.flags = (uint8_t)(held & ORBIT_LIVE_FLAGS);
            memcpy(c.input.axes, axes, sizeof axes);
            exchange(&c, (int)(held & ORBIT_BUTTONS), now);
        }
        if ((int32_t)(now-next_draw)>=0) {
            draw(renderer,&c,held,now);
            next_draw = now+33;
        }
        SDL_Delay(4);
    }
    close_link(&c);
    if (pad) SDL_GameControllerClose(pad);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return smoke && !tested ? 1 : 0;
}
