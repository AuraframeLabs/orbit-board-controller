#define _POSIX_C_SOURCE 200809L
#include "sdl_interface.h"
#include "glyphs.h"
#include "../source/PerformanceProtocol.h"
#include "../source/Banks.h"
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
       KEY_LEFTBIT=1024, KEY_RIGHTBIT=2048, KEY_TAP=4096, KEY_SCENE=8192, KEY_CLEAR=16384 };

typedef struct {
    int values[10];
    int fd, config, cursor, has_ack, bank, bank_counter, sent_counter;
    uint32_t code, session, last_tx, last_ack;
    uint16_t seq, ack_seq;
    int sent;
    OrbitPerformance previous_input, input;
    uint16_t rhythm;
    uint8_t options;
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
    c->options = 0;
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
        [PAD_START] = KEY_OK, [PAD_UP] = KEY_UPBIT, [PAD_DOWN] = KEY_DOWNBIT,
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
    box(r,x,y,452,180,0x211934);
    label(r,x+14,y+11,2,tone,name);
    box(r,x+14,y+44,424,78,0x17152c);
    for (int i=1; i<8; ++i)
        box(r,x+14+i*53,y+44,1,78,i==4?0x776599:0x352b50);
    box(r,x+14,y+82,424,1,0x776599);
    const int xp = x+225+sx*192/127, yp = y+82-sy*31/127;
    box(r,xp-10,yp,21,1,tone);
    box(r,xp,yp-10,1,21,tone);
    box(r,xp-4,yp-4,9,9,tone);
    box(r,xp-1,yp-1,3,3,0x111322);
    label(r,x+17,y+126,2,0xccc3e4,horizontal);
    label(r,x+17,y+152,2,0xccc3e4,vertical);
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
    // Draw a pair of shallow orbital traces in the open space in the title bar.
    for (int lane=0; lane<2; ++lane) {
        for (int i=0; i<=90; ++i) {
            const int x=420+i*2;
            const int offset=x-510;
            const int y=37+lane*21+offset*offset/280;
            box(r,x,y,2,1,lane==0?0x60467f:0x4f3b6d);
        }
    }
    box(r,543,40,4,4,0xb389cf);
    label(r,38,30,4,white,"ORBIT BOARD");
    label(r,40,88,2,soft,"PERFORMANCE FX");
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
        box(r,37,128,948,3,0x695384);
        const char *names[]={"CHOP","PHRASE","ECHO","HALF TIME","FREEZE"};
        const char *buttons[]={"L1","R1","Y","L2","R2"};
        for (int i=0; i<5; i++) {
            int x=37+i*191;
            int on = (held&(1u<<i))!=0;
            box(r,x,150,183,83,on?0x303d63:0x241d3c);
            box(r,x,150,183,2,on?teal:0x513d69);
            label(r,x+11,156,2,on?teal:soft,buttons[i]);
            label(r,x+11,190,2,white,names[i]);
        }
        char bank[48];
        snprintf(bank, sizeof bank, "PHRASE BANK   %s", orbit_bank_names[c->bank]);
        label(r,39,252,2,teal,bank);
        label(r,630,252,2,soft,"D-PAD LEFT / RIGHT");
        stick(r,37,305,c->input.axes[0],c->input.axes[1],"LEFT STICK","X  Scene blend","UP  Spectral Smear",teal);
        stick(r,533,305,c->input.axes[2],c->input.axes[3],"RIGHT STICK",
              held&ORBIT_FREEZE?"X  Grain scan": "X  Bend with R1",
              held&ORBIT_FREEZE?"Y  Grain spread": "Y  Glide speed",orange);
        const unsigned wave = c->options;
        label(r,39,511,2,wave & ORBIT_OPTION_SCENE?teal:soft,"L3  Scene Morph");
        label(r,350,511,2,wave & ORBIT_OPTION_ANSWER?teal:soft,"UP  Answer Back");
        label(r,670,511,2,wave & ORBIT_OPTION_BASS?teal:soft,"DOWN  Bass Protect");
        label(r,39,567,2,white,"RHYTHM IMPRINT");
        label(r,529,567,2,soft,"X  Tap step    R3  Clear");
        for (int i=0; i<16; ++i) {
            int x=37+i*59;
            int on=(c->rhythm&(1u<<i))!=0;
            box(r,x,606,54,40,on?0x484381:i%4==0?0x3a2b57:0x241d3c);
            if (on) box(r,x,606,54,2,teal);
        }
        label(r,39,680,2,soft,"SELECT Setup    A Reconnect    B Exit");
    }
    if (c->error[0]) label(r,46,702,2,orange,c->error);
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
    int running = 1, tested = 0;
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
            if (elapsed >= 1250) { tested = linked(&c,now); break; }
        }
        unsigned press = held & ~previous;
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
        if (press & KEY_OK) start_link(&c,c.config);
        if (!c.config) {
            if (linked(&c, now)) {
                if (press & KEY_LEFTBIT) c.bank_counter = (c.bank_counter + 3) & ORBIT_BANK_MASK;
                if (press & KEY_RIGHTBIT) c.bank_counter = (c.bank_counter + 1) & ORBIT_BANK_MASK;
                if (press & KEY_TAP) ++c.input.actions[ORBIT_TAP];
                if (press & KEY_CLEAR) ++c.input.actions[ORBIT_CLEAR];
                if (press & KEY_UPBIT) ++c.input.actions[ORBIT_ANSWER];
                if (press & KEY_DOWNBIT) ++c.input.actions[ORBIT_BASS];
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
