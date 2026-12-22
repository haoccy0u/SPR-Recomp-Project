// Internal interface between the local wireless service, its virtual sockets and Winsock.
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "lan_win.h"

#define LAN_DATA_MAX 65400
#define LAN_BROADCAST 255
typedef struct { uint32_t address; uint16_t port; } LanEndpoint; // network order
typedef struct {
    uint64_t target, cookie;
    LanId session;
    uint32_t revision;
    uint16_t sport, dport;
    uint8_t kind, src, dst, reserved;
    uint32_t signature;
} LanHeader;

int lan_wire_open(const LanOptions *o);
void lan_wire_close(void);
uint64_t lan_wire_id(void);
int lan_wire_send(LanEndpoint to, const LanHeader *h, const void *data, size_t len);
int lan_random(void *dst, size_t size);
int lan_proof(const LanSecurity *security, const void *msg, size_t len, uint8_t out[32]);

// Service state, the send buffer and guest descriptors share one lock. No wait
// holds the lock and the receiver never calls back into guest code.
extern SRWLOCK lan_lock;
extern CONDITION_VARIABLE lan_wake;
extern LanOptions lan_options;
void lan_log(const char *fmt, ...);
void lan_receive(LanEndpoint from, uint64_t sender, uint32_t serial, const LanHeader *h, const void *data, size_t len);
void lan_tick(uint64_t now);
uint32_t lan_local_ip(void);
int lan_transmit(uint32_t address, uint16_t sport, uint16_t dport, const void *data, size_t len);
void lan_deliver(uint8_t src, uint16_t sport, uint16_t dport, const void *data, size_t len);
void lan_flush_datagrams(void);
int64_t lan_socket_call(enum LanOp op, const uint64_t *args);
