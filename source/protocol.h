#ifndef ORBIT_PROTOCOL_H
#define ORBIT_PROTOCOL_H
#include <stdint.h>

enum {
    ORBIT_BANK_META = 0x80, ORBIT_BANK_MASK = 3,
    ORBIT_PORT = 38322, ORBIT_PACKET = 16, ORBIT_STATE = 1, ORBIT_ACK = 2,
    ORBIT_CHOP = 1, ORBIT_PHRASE = 2, ORBIT_ECHO = 4, ORBIT_BUTTONS = 7
};

typedef struct {
    uint32_t session;
    uint32_t code;
    uint16_t sequence;
    uint8_t kind;
    uint8_t buttons;
    uint8_t bank;
} OrbitPacket;

static inline void orbit_put32(uint8_t *out, uint32_t value)
{
    for (int i = 0; i < 4; ++i) out[i] = (uint8_t)(value >> (24 - i * 8));
}

static inline uint32_t orbit_get32(const uint8_t *in)
{
    uint32_t number = 0;
    for (int i = 0; i < 4; ++i) number = (number << 8) | in[i];
    return number;
}

static inline void orbit_encode(uint8_t *out, const OrbitPacket *message)
{
    out[0] = 'O'; out[1] = 'B'; out[2] = 1; out[3] = message->kind;
    orbit_put32(out + 4, message->session);
    orbit_put32(out + 8, message->code);
    out[12] = (uint8_t)(message->sequence >> 8);
    out[13] = (uint8_t)message->sequence;
    out[14] = message->buttons;
    out[15] = message->bank;
}

static inline int orbit_decode(OrbitPacket *message, const uint8_t *data, int size)
{
    if (size != ORBIT_PACKET || data[0] != 'O' || data[1] != 'B' || data[2] != 1
        || (data[3] != ORBIT_STATE && data[3] != ORBIT_ACK) || (data[14] & ~ORBIT_BUTTONS)
        || (data[15] != 0 && (data[15] & ~ORBIT_BANK_MASK) != ORBIT_BANK_META)) return 0;
    message->kind = data[3];
    message->session = orbit_get32(data + 4);
    message->code = orbit_get32(data + 8);
    message->sequence = (uint16_t)((data[12] << 8) | data[13]);
    message->buttons = data[14];
    message->bank = data[15];
    return message->session != 0 && message->code >= 100000 && message->code <= 999999;
}
#endif
