/* SPDX-License-Identifier: GPL-3.0-or-later */
/* net: purely self-hosted multiplayer (D-005) — TCP listen server, direct
 * IP:port join, welcome state-sync snapshot, UDP LAN discovery, and lockstep. */
#ifndef SWAT3_NET_H
#define SWAT3_NET_H

#include <stddef.h>
#include <stdint.h>

#include "input/input.h"

const char *swat3_net_component(void);

#define SWAT3_NET_IPV4_TEXT    16
#define SWAT3_NET_ENDPOINT_TEXT 22
#define SWAT3_NET_DEFAULT_PORT 27960
#define SWAT3_NET_LAN_PORT     27963
#define SWAT3_NET_LAN_MAX_HOSTS 8
#define SWAT3_NET_DEFAULT_PLAYERS 5
#define SWAT3_NET_MAX_PLAYERS  10
#define SWAT3_NET_MAX_INPUT_BUFFER 6u
#define SWAT3_NET_MAX_SNAP     (240u * 1024u)
#define SWAT3_NET_VERSION_MISMATCH (-2)
#define SWAT3_NET_TIMED_OUT (-3)

enum swat3_net_mode {
  SWAT3_NET_OFF = 0,
  SWAT3_NET_HOST,
  SWAT3_NET_CLIENT
};

enum swat3_mp_gamemode {
  SWAT3_MP_COOP = 0,
  SWAT3_MP_TEAM_COOP = 1,
  SWAT3_MP_DEATHMATCH = 2,
  SWAT3_MP_TEAM_DEATHMATCH = 3,
  SWAT3_MP_LAST_MAN_STANDING = 4,
  SWAT3_MP_BARRICADED_SUSPECTS = 5,
  SWAT3_MP_VIP_ESCORT = 6,
  SWAT3_MP_RAPID_DEPLOYMENT = 7,
  SWAT3_MP_SMASH_AND_GRAB = 8,
  SWAT3_MP_MODE_COUNT = 9
};

const char *swat3_net_gamemode_name(enum swat3_mp_gamemode mode);

struct swat3_net_slot_in {
  uint32_t actions;
  float move_x, move_y;
  float look_dx, look_dy;
};

struct swat3_net_frame {
  uint64_t tickno;
  uint32_t active_mask;
  int redeploy;
  uint64_t state_hash;
  struct swat3_net_slot_in slots[SWAT3_NET_MAX_PLAYERS];
};

struct swat3_net_lan_beacon {
  char server_name[32];
  char map_name[32];
  uint16_t tcp_port;
  uint8_t cur_players;
  uint8_t max_players;
  uint8_t gamemode;
};

struct swat3_net_lan_host {
  struct swat3_net_lan_beacon beacon;
  char ip[SWAT3_NET_IPV4_TEXT];
  uint32_t last_seen_ms;
};

struct swat3_net;

struct swat3_net *swat3_net_create(void);
void swat3_net_destroy(struct swat3_net *n);
void swat3_net_disconnect(struct swat3_net *n);

int swat3_net_host(struct swat3_net *n, uint16_t tcp_port, int max_players,
                   enum swat3_mp_gamemode gamemode, const char *map_name);
int swat3_net_host_buffered(struct swat3_net *n, uint16_t tcp_port, int max_players,
                            enum swat3_mp_gamemode gamemode, const char *map_name,
                            unsigned input_buffer);
int swat3_net_parse_port(const char *text, uint16_t *port);
/* An IPv4 address may omit its port to use SWAT3_NET_DEFAULT_PORT. */
int swat3_net_parse_endpoint(const char *text, char ip[SWAT3_NET_IPV4_TEXT], uint16_t *port);
/* Returns SWAT3_NET_TIMED_OUT when the connection deadline expires. */
int swat3_net_join(struct swat3_net *n, const char *host_ip, uint16_t tcp_port);
uint16_t swat3_net_bound_port(const struct swat3_net *n);
int swat3_net_connected_peers(const struct swat3_net *n);
int swat3_net_host_capacity(const struct swat3_net *n);
void swat3_net_set_host_map(struct swat3_net *n, const char *map);
enum swat3_net_mode swat3_net_mode(const struct swat3_net *n);
/* Opt-in transport owned by the TCP session. The client waits for its slot. */
struct swat3_voip;
struct swat3_voip *swat3_net_voice(struct swat3_net *n, int enabled);
enum swat3_mp_gamemode swat3_net_gamemode(const struct swat3_net *n);
int swat3_net_assigned_slot(const struct swat3_net *n);

/* Host updates current simulation snapshot before stepping so newly accepted
 * clients receive the exact state at the join tick; client pops it once
 * (returns 1 on exact-size match, 0 when no snapshot pending, -1 on size mismatch). */
void swat3_net_set_host_snapshot(struct swat3_net *n, const void *snap, size_t len);
/* Announce a scene switch to connected peers before loading the new map. */
int swat3_net_request_redeploy(struct swat3_net *n);
int swat3_net_pop_join_snapshot(struct swat3_net *n, void *out_snap, size_t cap);
/* Variable-length form for the world and scene welcome payload. */
int swat3_net_take_join_snapshot(struct swat3_net *n, void *out_snap, size_t cap, size_t *length);

/* The first client exchange negotiates the input layout with a neutral frame.
 * Client receive and step can return SWAT3_NET_VERSION_MISMATCH or SWAT3_NET_TIMED_OUT. */
int swat3_net_client_send(struct swat3_net *n, uint64_t tickno,
                          const struct swat3_input_state *local_in);
int swat3_net_client_recv(struct swat3_net *n, struct swat3_net_frame *out_frame);
int swat3_net_step_tick(struct swat3_net *n, uint64_t tickno,
                        const struct swat3_input_state *local_in,
                        uint64_t local_state_hash,
                        struct swat3_net_frame *out_frame);

int swat3_net_lan_send_beacon(uint16_t udp_port,
                              const struct swat3_net_lan_beacon *b);
#ifdef _WIN32
/* Winsock SOCKET is a UINT_PTR. Keep Winsock headers out of the public API. */
typedef uintptr_t swat3_net_lan_sock_t;
#else
typedef int swat3_net_lan_sock_t;
#endif

/* Returns 0 for a beacon, -2 for a discarded datagram, or -1 when no data is read. */
int swat3_net_lan_recv_beacon(swat3_net_lan_sock_t udp_sock, struct swat3_net_lan_beacon *out,
                              char *out_ip, size_t ip_cap);
swat3_net_lan_sock_t swat3_net_lan_open_listener(uint16_t udp_port);
void swat3_net_lan_close_listener(swat3_net_lan_sock_t udp_sock);

/* Host announcements and browser maintenance use wall time, outside lockstep.
 * A zero UDP port selects the normal LAN port. Returns 1 on a browser change. */
int swat3_net_lan_poll(struct swat3_net *n, int browse, uint16_t udp_port, uint32_t now_ms);
const struct swat3_net_lan_host *swat3_net_lan_hosts(const struct swat3_net *n, size_t *count);
int swat3_net_lan_listening(const struct swat3_net *n);

#endif
