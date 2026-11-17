/* SPDX-License-Identifier: GPL-3.0-or-later */
/* net: purely self-hosted multiplayer (D-005) — TCP listen server, direct
 * IP:port join, welcome state-sync snapshot, UDP LAN discovery, and lockstep. */
#define _POSIX_C_SOURCE 200809L
#include "net/net.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

const char *swat3_net_component(void)
{
  return "net";
}

struct swat3_net {
  enum swat3_net_mode mode;
  enum swat3_mp_gamemode gamemode;
  char map_name[32];
  int max_players;
  int assigned_slot;
  uint16_t bound_port;
  int listen_fd;
  int peer_fds[SWAT3_NET_MAX_PLAYERS];
  int welcome_sent[SWAT3_NET_MAX_PLAYERS];

  int welcomed;
  uint8_t host_snap[SWAT3_NET_MAX_SNAP];
  size_t host_snap_len;
  uint8_t join_snap[SWAT3_NET_MAX_SNAP];
  size_t join_snap_len;
  int has_join_snap;
};

static void wr_u32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

static void wr_u64(uint8_t *p, uint64_t v)
{
  wr_u32(p, (uint32_t)v);
  wr_u32(p + 4, (uint32_t)(v >> 32));
}

static void wr_f32(uint8_t *p, float f)
{
  uint32_t u;
  memcpy(&u, &f, 4);
  wr_u32(p, u);
}

static uint32_t rd_u32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t rd_u64(const uint8_t *p)
{
  return (uint64_t)rd_u32(p) | ((uint64_t)rd_u32(p + 4) << 32);
}

static float rd_f32(const uint8_t *p)
{
  uint32_t u = rd_u32(p);
  float f;
  memcpy(&f, &u, 4);
  return f;
}

static void configure_peer_sock(int fd)
{
  int one = 1;
  (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
#ifdef SO_NOSIGPIPE
  (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
  struct timeval tv = { 0, 150000 };
  (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static int send_flags(void)
{
#ifdef MSG_NOSIGNAL
  return MSG_NOSIGNAL;
#else
  return 0;
#endif
}

static int write_all(int fd, const void *buf, size_t len)
{
  const uint8_t *p = buf;
  size_t off = 0;
  while (off < len) {
    ssize_t n = send(fd, p + off, len - off, send_flags());
    if (n <= 0) {
      if (n < 0 && errno == EINTR)
        continue;
      return -1;
    }
    off += (size_t)n;
  }
  return 0;
}

static int read_all(int fd, void *buf, size_t len)
{
  uint8_t *p = buf;
  size_t off = 0;
  while (off < len) {
    ssize_t n = recv(fd, p + off, len - off, 0);
    if (n <= 0) {
      if (n < 0 && errno == EINTR)
        continue;
      return -1;
    }
    off += (size_t)n;
  }
  return 0;
}

struct swat3_net *swat3_net_create(void)
{
  struct swat3_net *n = calloc(1, sizeof *n);
  if (!n)
    return NULL;
  n->listen_fd = -1;
  for (int i = 0; i < SWAT3_NET_MAX_PLAYERS; i++)
    n->peer_fds[i] = -1;
  return n;
}

static void close_all(struct swat3_net *n)
{
  if (n->listen_fd >= 0) {
    close(n->listen_fd);
    n->listen_fd = -1;
  }
  for (int i = 0; i < SWAT3_NET_MAX_PLAYERS; i++) {
    if (n->peer_fds[i] >= 0) {
      close(n->peer_fds[i]);
      n->peer_fds[i] = -1;
    }
    n->welcome_sent[i] = 0;
  }
  n->mode = SWAT3_NET_OFF;
  n->assigned_slot = 0;
  n->bound_port = 0;
  n->welcomed = 0;
  n->has_join_snap = 0;
  n->join_snap_len = 0;
}

void swat3_net_disconnect(struct swat3_net *n)
{
  if (n)
    close_all(n);
}

void swat3_net_destroy(struct swat3_net *n)
{
  if (!n)
    return;
  close_all(n);
  free(n);
}

int swat3_net_host(struct swat3_net *n, uint16_t tcp_port, int max_players,
                   enum swat3_mp_gamemode gamemode, const char *map_name)
{
  if (!n)
    return -1;
  close_all(n);
  if (max_players < 2) max_players = 2;
  if (max_players > SWAT3_NET_MAX_PLAYERS) max_players = SWAT3_NET_MAX_PLAYERS;

  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0)
    return -1;
  int one = 1;
  (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof addr);
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(tcp_port);

  if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 ||
      listen(fd, SWAT3_NET_MAX_PLAYERS) != 0) {
    close(fd);
    return -1;
  }
  socklen_t alen = sizeof addr;
  if (getsockname(fd, (struct sockaddr *)&addr, &alen) == 0)
    n->bound_port = ntohs(addr.sin_port);
  else
    n->bound_port = tcp_port;

  int flags = fcntl(fd, F_GETFL, 0);
  if (flags >= 0)
    (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);

  n->listen_fd = fd;
  n->mode = SWAT3_NET_HOST;
  n->assigned_slot = 0;
  n->gamemode = gamemode;
  n->max_players = max_players;
  snprintf(n->map_name, sizeof n->map_name, "%s", map_name ? map_name : "MissionA");
  return 0;
}

int swat3_net_join(struct swat3_net *n, const char *host_ip, uint16_t tcp_port)
{
  if (!n || !host_ip || tcp_port == 0)
    return -1;
  close_all(n);

  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0)
    return -1;
  configure_peer_sock(fd);

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof addr);
  addr.sin_family = AF_INET;
  addr.sin_port = htons(tcp_port);
  if (inet_pton(AF_INET, host_ip, &addr.sin_addr) != 1) {
    close(fd);
    return -1;
  }
  if (connect(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
    close(fd);
    return -1;
  }
  n->peer_fds[0] = fd;
  n->mode = SWAT3_NET_CLIENT;
  n->assigned_slot = 1;
  n->bound_port = tcp_port;
  return 0;
}

uint16_t swat3_net_bound_port(const struct swat3_net *n)
{
  return n ? n->bound_port : 0;
}

enum swat3_net_mode swat3_net_mode(const struct swat3_net *n)
{
  return n ? n->mode : SWAT3_NET_OFF;
}

int swat3_net_assigned_slot(const struct swat3_net *n)
{
  return n ? n->assigned_slot : 0;
}

int swat3_net_connected_peers(const struct swat3_net *n)
{
  if (!n)
    return 0;
  int c = 0;
  for (int i = 0; i < SWAT3_NET_MAX_PLAYERS; i++) {
    if (n->peer_fds[i] >= 0)
      c++;
  }
  return c;
}

void swat3_net_set_host_snapshot(struct swat3_net *n, const void *snap, size_t len)
{
  if (!n || !snap || len == 0 || len > SWAT3_NET_MAX_SNAP)
    return;
  memcpy(n->host_snap, snap, len);
  n->host_snap_len = len;
}

int swat3_net_pop_join_snapshot(struct swat3_net *n, void *out_snap, size_t cap)
{
  if (!n || !out_snap || !n->has_join_snap)
    return 0;
  n->has_join_snap = 0;
  if (cap == 0 || n->join_snap_len != cap) {
    n->join_snap_len = 0;
    return -1;
  }
  memcpy(out_snap, n->join_snap, cap);
  n->join_snap_len = 0;
  return 1;
}

/* Explicit zero-padding wire formats:
 * Client packet: 28 bytes [u64 tickno, u32 actions, f32 mx, my, ldx, ldy]
 * Welcome hdr:   12 bytes [u32 magic=0x5357334e, u32 slot, u32 snap_len] + snap_bytes
 * Frame packet:  220 bytes [u64 tickno, u32 mask, u64 hash, 10 * 20B slots]
 */
#define WIRE_MAGIC_WELCOME 0x5357334eu
#define WIRE_CLIENT_LEN    28u
#define WIRE_FRAME_LEN     (20u + SWAT3_NET_MAX_PLAYERS * 20u)

int swat3_net_client_send(struct swat3_net *n, uint64_t tickno,
                          const struct swat3_input_state *local_in)
{
  if (!n || !local_in || n->mode != SWAT3_NET_CLIENT || n->peer_fds[0] < 0)
    return -1;
  uint8_t buf[WIRE_CLIENT_LEN];
  memset(buf, 0, sizeof buf);
  wr_u64(buf + 0, tickno);
  wr_u32(buf + 8, local_in->actions);
  wr_f32(buf + 12, local_in->move_x);
  wr_f32(buf + 16, local_in->move_y);
  wr_f32(buf + 20, local_in->look_dx);
  wr_f32(buf + 24, local_in->look_dy);
  if (write_all(n->peer_fds[0], buf, sizeof buf) != 0) {
    close_all(n);
    return -1;
  }
  return 0;
}

int swat3_net_client_recv(struct swat3_net *n, struct swat3_net_frame *out_frame)
{
  if (!n || !out_frame || n->mode != SWAT3_NET_CLIENT || n->peer_fds[0] < 0)
    return -1;
  int fd = n->peer_fds[0];

  if (!n->welcomed) {
    uint8_t whdr[12];
    if (read_all(fd, whdr, sizeof whdr) != 0 ||
        rd_u32(whdr + 0) != WIRE_MAGIC_WELCOME) {
      close_all(n);
      return -1;
    }
    uint32_t slot = rd_u32(whdr + 4);
    uint32_t slen = rd_u32(whdr + 8);
    if (slot >= SWAT3_NET_MAX_PLAYERS || slen > SWAT3_NET_MAX_SNAP) {
      close_all(n);
      return -1;
    }
    if (slen > 0) {
      if (read_all(fd, n->join_snap, slen) != 0) {
        close_all(n);
        return -1;
      }
      n->join_snap_len = slen;
      n->has_join_snap = 1;
    }
    n->assigned_slot = (int)slot;
    n->welcomed = 1;
  }

  uint8_t fbuf[WIRE_FRAME_LEN];
  if (read_all(fd, fbuf, sizeof fbuf) != 0) {
    close_all(n);
    return -1;
  }
  memset(out_frame, 0, sizeof *out_frame);
  out_frame->tickno = rd_u64(fbuf + 0);
  out_frame->active_mask = rd_u32(fbuf + 8);
  out_frame->state_hash = rd_u64(fbuf + 12);
  for (int s = 0; s < SWAT3_NET_MAX_PLAYERS; s++) {
    const uint8_t *sp = fbuf + 20u + (size_t)s * 20u;
    out_frame->slots[s].actions = rd_u32(sp + 0);
    out_frame->slots[s].move_x  = rd_f32(sp + 4);
    out_frame->slots[s].move_y  = rd_f32(sp + 8);
    out_frame->slots[s].look_dx = rd_f32(sp + 12);
    out_frame->slots[s].look_dy = rd_f32(sp + 16);
  }
  return 0;
}

int swat3_net_step_tick(struct swat3_net *n, uint64_t tickno,
                        const struct swat3_input_state *local_in,
                        uint64_t local_state_hash,
                        struct swat3_net_frame *out_frame)
{
  if (!n || !local_in || !out_frame)
    return -1;
  memset(out_frame, 0, sizeof *out_frame);
  out_frame->tickno = tickno;
  out_frame->state_hash = local_state_hash;

  struct swat3_net_slot_in my_slot = {
    local_in->actions, local_in->move_x, local_in->move_y,
    local_in->look_dx, local_in->look_dy
  };

  if (n->mode == SWAT3_NET_OFF) {
    out_frame->active_mask = 1u;
    out_frame->slots[0] = my_slot;
    return 0;
  }

  if (n->mode == SWAT3_NET_HOST) {
    while (n->listen_fd >= 0) {
      int cfd = accept(n->listen_fd, NULL, NULL);
      if (cfd < 0)
        break;
      configure_peer_sock(cfd);
      int placed = 0;
      for (int s = 1; s < n->max_players; s++) {
        if (n->peer_fds[s] < 0) {
          n->peer_fds[s] = cfd;
          n->welcome_sent[s] = 0;
          placed = 1;
          break;
        }
      }
      if (!placed)
        close(cfd);
    }

    out_frame->active_mask = 1u;
    out_frame->slots[0] = my_slot;

    for (int s = 1; s < n->max_players; s++) {
      int fd = n->peer_fds[s];
      if (fd < 0)
        continue;
      uint8_t cbuf[WIRE_CLIENT_LEN];
      if (read_all(fd, cbuf, sizeof cbuf) != 0) {
        close(fd);
        n->peer_fds[s] = -1;
        n->welcome_sent[s] = 0;
        continue;
      }
      uint64_t ctick = rd_u64(cbuf + 0);
      /* Once welcomed, client tick number must strictly match host lockstep tick */
      if (n->welcome_sent[s] && ctick != tickno) {
        close(fd);
        n->peer_fds[s] = -1;
        n->welcome_sent[s] = 0;
        continue;
      }
      if (!n->welcome_sent[s]) {
        uint8_t whdr[12];
        memset(whdr, 0, sizeof whdr);
        wr_u32(whdr + 0, WIRE_MAGIC_WELCOME);
        wr_u32(whdr + 4, (uint32_t)s);
        wr_u32(whdr + 8, (uint32_t)n->host_snap_len);
        if (write_all(fd, whdr, sizeof whdr) != 0 ||
            (n->host_snap_len > 0 &&
             write_all(fd, n->host_snap, n->host_snap_len) != 0)) {
          close(fd);
          n->peer_fds[s] = -1;
          continue;
        }
        n->welcome_sent[s] = 1;
      }

      out_frame->active_mask |= (1u << s);
      out_frame->slots[s].actions = rd_u32(cbuf + 8);
      out_frame->slots[s].move_x  = rd_f32(cbuf + 12);
      out_frame->slots[s].move_y  = rd_f32(cbuf + 16);
      out_frame->slots[s].look_dx = rd_f32(cbuf + 20);
      out_frame->slots[s].look_dy = rd_f32(cbuf + 24);
    }

    uint8_t fbuf[WIRE_FRAME_LEN];
    memset(fbuf, 0, sizeof fbuf);
    wr_u64(fbuf + 0, out_frame->tickno);
    wr_u32(fbuf + 8, out_frame->active_mask);
    wr_u64(fbuf + 12, out_frame->state_hash);
    for (int s = 0; s < SWAT3_NET_MAX_PLAYERS; s++) {
      uint8_t *sp = fbuf + 20u + (size_t)s * 20u;
      wr_u32(sp + 0, out_frame->slots[s].actions);
      wr_f32(sp + 4, out_frame->slots[s].move_x);
      wr_f32(sp + 8, out_frame->slots[s].move_y);
      wr_f32(sp + 12, out_frame->slots[s].look_dx);
      wr_f32(sp + 16, out_frame->slots[s].look_dy);
    }

    for (int s = 1; s < n->max_players; s++) {
      int fd = n->peer_fds[s];
      if (fd >= 0 && write_all(fd, fbuf, sizeof fbuf) != 0) {
        close(fd);
        n->peer_fds[s] = -1;
        n->welcome_sent[s] = 0;
      }
    }
    return 0;
  }

  if (swat3_net_client_send(n, tickno, local_in) != 0)
    return -1;
  return swat3_net_client_recv(n, out_frame);
}

int swat3_net_lan_send_beacon(uint16_t udp_port,
                              const struct swat3_net_lan_beacon *b)
{
  if (!b)
    return -1;
  int s = socket(AF_INET, SOCK_DGRAM, 0);
  if (s < 0)
    return -1;
  int one = 1;
  (void)setsockopt(s, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);

  uint8_t wire[69];
  memset(wire, 0, sizeof wire);
  memcpy(wire + 0, b->server_name, 32);
  memcpy(wire + 32, b->map_name, 32);
  wire[64] = (uint8_t)(b->tcp_port & 0xffu);
  wire[65] = (uint8_t)(b->tcp_port >> 8);
  wire[66] = b->cur_players;
  wire[67] = b->max_players;
  wire[68] = b->gamemode;

  struct sockaddr_in dst;
  memset(&dst, 0, sizeof dst);
  dst.sin_family = AF_INET;
  dst.sin_port = htons(udp_port ? udp_port : SWAT3_NET_LAN_PORT);
  dst.sin_addr.s_addr = htonl(INADDR_BROADCAST);
  ssize_t n = sendto(s, wire, sizeof wire, 0, (struct sockaddr *)&dst, sizeof dst);
  if (n != (ssize_t)sizeof wire) {
    dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    n = sendto(s, wire, sizeof wire, 0, (struct sockaddr *)&dst, sizeof dst);
  }
  close(s);
  return (n == (ssize_t)sizeof wire) ? 0 : -1;
}

int swat3_net_lan_open_listener(uint16_t udp_port)
{
  int s = socket(AF_INET, SOCK_DGRAM, 0);
  if (s < 0)
    return -1;
  int one = 1;
  (void)setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof addr);
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(udp_port ? udp_port : SWAT3_NET_LAN_PORT);
  if (bind(s, (struct sockaddr *)&addr, sizeof addr) != 0) {
    close(s);
    return -1;
  }
  int flags = fcntl(s, F_GETFL, 0);
  if (flags >= 0)
    (void)fcntl(s, F_SETFL, flags | O_NONBLOCK);
  return s;
}

int swat3_net_lan_recv_beacon(int udp_sock, struct swat3_net_lan_beacon *out,
                              char *out_ip, size_t ip_cap)
{
  if (udp_sock < 0 || !out)
    return -1;
  uint8_t wire[69];
  struct sockaddr_in src;
  socklen_t slen = sizeof src;
  ssize_t n = recvfrom(udp_sock, wire, sizeof wire, 0,
                       (struct sockaddr *)&src, &slen);
  if (n != (ssize_t)sizeof wire)
    return -1;
  memset(out, 0, sizeof *out);
  memcpy(out->server_name, wire + 0, 31);
  memcpy(out->map_name, wire + 32, 31);
  out->tcp_port = (uint16_t)wire[64] | ((uint16_t)wire[65] << 8);
  out->cur_players = wire[66];
  out->max_players = wire[67];
  out->gamemode = wire[68];
  if (out_ip && ip_cap > 0)
    (void)inet_ntop(AF_INET, &src.sin_addr, out_ip, (socklen_t)ip_cap);
  return 0;
}

void swat3_net_lan_close_listener(int udp_sock)
{
  if (udp_sock >= 0)
    close(udp_sock);
}
