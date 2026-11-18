/* SPDX-License-Identifier: GPL-3.0-or-later */
/* net: purely self-hosted multiplayer (D-005) — TCP listen server, direct
 * IP:port join, welcome state-sync snapshot, UDP LAN discovery, and lockstep. */
#ifndef SWAT3_NET_H
#define SWAT3_NET_H

#include <stddef.h>
#include <stdint.h>

#include "input/input.h"

const char *swat3_net_component(void);

#define SWAT3_NET_DEFAULT_PORT 27960
#define SWAT3_NET_LAN_PORT     27963
#define SWAT3_NET_MAX_PLAYERS  10
#define SWAT3_NET_MAX_SNAP     (36u * 1024u)

enum swat3_net_mode {
  SWAT3_NET_OFF = 0,
  SWAT3_NET_HOST,
  SWAT3_NET_CLIENT
};

enum swat3_mp_gamemode {
  SWAT3_MP_COOP = 0,
  SWAT3_MP_TEAM_COOP,
  SWAT3_MP_DEATHMATCH
};

struct swat3_net_slot_in {
  uint32_t actions;
  float move_x, move_y;
  float look_dx, look_dy;
};

struct swat3_net_frame {
  uint64_t tickno;
  uint32_t active_mask;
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

struct swat3_net;

struct swat3_net *swat3_net_create(void);
void swat3_net_destroy(struct swat3_net *n);
void swat3_net_disconnect(struct swat3_net *n);

int swat3_net_host(struct swat3_net *n, uint16_t tcp_port, int max_players,
                   enum swat3_mp_gamemode gamemode, const char *map_name);
int swat3_net_join(struct swat3_net *n, const char *host_ip, uint16_t tcp_port);
uint16_t swat3_net_bound_port(const struct swat3_net *n);
int swat3_net_connected_peers(const struct swat3_net *n);
enum swat3_net_mode swat3_net_mode(const struct swat3_net *n);
int swat3_net_assigned_slot(const struct swat3_net *n);

/* Host updates current simulation snapshot before stepping so newly accepted
 * clients receive the exact state at the join tick; client pops it once
 * (returns 1 on exact-size match, 0 when no snapshot pending, -1 on size mismatch). */
void swat3_net_set_host_snapshot(struct swat3_net *n, const void *snap, size_t len);
int swat3_net_pop_join_snapshot(struct swat3_net *n, void *out_snap, size_t cap);

int swat3_net_client_send(struct swat3_net *n, uint64_t tickno,
                          const struct swat3_input_state *local_in);
int swat3_net_client_recv(struct swat3_net *n, struct swat3_net_frame *out_frame);
int swat3_net_step_tick(struct swat3_net *n, uint64_t tickno,
                        const struct swat3_input_state *local_in,
                        uint64_t local_state_hash,
                        struct swat3_net_frame *out_frame);

int swat3_net_lan_send_beacon(uint16_t udp_port,
                              const struct swat3_net_lan_beacon *b);
int swat3_net_lan_recv_beacon(int udp_sock, struct swat3_net_lan_beacon *out,
                              char *out_ip, size_t ip_cap);
int swat3_net_lan_open_listener(uint16_t udp_port);
void swat3_net_lan_close_listener(int udp_sock);

#endif
