/* SPDX-License-Identifier: GPL-3.0-or-later */
/* net: purely self-hosted multiplayer (D-005) — TCP listen server, direct
 * IP:port join, welcome state-sync snapshot, UDP LAN discovery, and lockstep. */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#define _POSIX_C_SOURCE 200809L
#include "net/net.h"
#include "net/voip.h"
#include "core/log.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/socket.h>
#include <sys/time.h>
#endif
#include <time.h>
#include <errno.h>
#ifndef _WIN32
#include <unistd.h>
#endif
#ifdef _WIN32
typedef SOCKET swat3_sock_t;
#define SWAT3_INVALID_SOCK INVALID_SOCKET
#define SWAT3_SOCK_VALID(s) ((s) != INVALID_SOCKET)

static int winsock_ready(void)
{
  static int initialized;
  WSADATA data;
  if (!initialized && WSAStartup(MAKEWORD(2, 2), &data) != 0)
    return 0;
  initialized = 1;
  return 1;
}
#define close closesocket
#define poll WSAPoll
#define MSG_DONTWAIT 0
#define SOCKET_ERROR_EAGAIN WSAEWOULDBLOCK
#define SOCKET_ERROR_EWOULDBLOCK WSAEWOULDBLOCK
#define SOCKET_ERROR_EINTR WSAEINTR
#define SOCKET_ERROR_EINPROGRESS WSAEWOULDBLOCK
#define SOCKET_ERROR_ETIMEDOUT WSAETIMEDOUT
#define SOCKET_ERROR_IS(e) (WSAGetLastError() == SOCKET_ERROR_##e)
#else
typedef int swat3_sock_t;
#define SWAT3_INVALID_SOCK (-1)
#define SWAT3_SOCK_VALID(s) ((s) >= 0)
#define SOCKET_ERROR_IS(e) (errno == (e))
#endif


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
  swat3_sock_t listen_fd;
  swat3_sock_t peer_fds[SWAT3_NET_MAX_PLAYERS];
  uint32_t peer_voip_token[SWAT3_NET_MAX_PLAYERS];
  uint32_t my_voip_token;
  int welcome_sent[SWAT3_NET_MAX_PLAYERS];
  uint64_t hello_deadline[SWAT3_NET_MAX_PLAYERS];
  unsigned input_buffer;
  unsigned host_input_index;
  struct swat3_net_slot_in host_inputs[SWAT3_NET_MAX_INPUT_BUFFER + 1];
  uint64_t client_input_frame;
  uint64_t peer_frame[SWAT3_NET_MAX_PLAYERS];
  unsigned stale_inputs[SWAT3_NET_MAX_PLAYERS];

  int welcomed;
  int redeploy_requested;
  int expect_scene_ready;
  uint32_t restoring_peers;
  uint64_t restore_deadline;
  uint8_t host_snap[SWAT3_NET_MAX_SNAP];
  size_t host_snap_len;
  uint8_t join_snap[SWAT3_NET_MAX_SNAP];
  size_t join_snap_len;
  int has_join_snap;

  struct swat3_voip *voip;
  int voip_tried;

  swat3_sock_t lan_fd;
  int lan_listener_tried;
  uint32_t lan_last_attempt_ms;
  int lan_advertised;
  uint32_t lan_last_advertisement_ms;
  struct swat3_net_lan_host lan_hosts[SWAT3_NET_LAN_MAX_HOSTS];
  size_t lan_count;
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

static void configure_peer_sock(swat3_sock_t fd)
{
  int one = 1;
  (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one);
#ifdef SO_NOSIGPIPE
  (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
#ifdef _WIN32
  DWORD ms = 150;
  (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, (const char *)&ms, sizeof ms);
#else
  struct timeval tv = { 0, 150000 };
  (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
#endif
}

static int send_flags(void)
{
#ifdef MSG_NOSIGNAL
  return MSG_NOSIGNAL;
#else
  return 0;
#endif
}

static int write_all(swat3_sock_t fd, const void *buf, size_t len)
{
  const char *p = buf;
  size_t off = 0;
  while (off < len) {
    ssize_t n = send(fd, p + off, len - off, send_flags());
    if (n <= 0) {
      if (n < 0 && SOCKET_ERROR_IS(EINTR))
        continue;
      return -1;
    }
    off += (size_t)n;
  }
  return 0;
}

enum {
  HOST_INPUT_WAIT_MS = 600,
  CLIENT_HELLO_WAIT_MS = 5000,
  NEW_SOCKET_PROBE_MS = 4,
  CLIENT_FRAME_WAIT_MS = 2000,
  SCENE_RESTORE_MS = 4000,
  RESTORING_HOST_WAIT_MS = 6000
};

static uint64_t monotonic_ms(void)
{
#ifdef _WIN32
  return (uint64_t)GetTickCount64();
#else
  struct timespec now = {0};
  (void)clock_gettime(CLOCK_MONOTONIC, &now);
  return (uint64_t)now.tv_sec * 1000 + (uint64_t)now.tv_nsec / 1000000;
#endif
}

static int read_all_before(swat3_sock_t fd, void *buf, size_t len, uint64_t deadline)
{
  char *p = buf;
  size_t off = 0;
  while (off < len) {
    const uint64_t now = monotonic_ms();
    const int wait_ms = now < deadline ? (int)(deadline - now) : 0;
    struct pollfd ready = {.fd = fd, .events = POLLIN};
    const int status = poll(&ready, 1, wait_ms);
    if (status == 0)
      return SWAT3_NET_TIMED_OUT;
    if (status < 0) {
      if (SOCKET_ERROR_IS(EINTR))
        continue;
      return -1;
    }
    const ssize_t n = recv(fd, p + off, len - off, MSG_DONTWAIT);
    if (n <= 0) {
      if (!n)
        return -1;
      if (SOCKET_ERROR_IS(EINTR))
        continue;
      if (SOCKET_ERROR_IS(EAGAIN) || SOCKET_ERROR_IS(EWOULDBLOCK)) {
        if (wait_ms)
          continue;
        return SWAT3_NET_TIMED_OUT;
      }
      return SOCKET_ERROR_IS(ETIMEDOUT) ? SWAT3_NET_TIMED_OUT : -1;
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
  n->listen_fd = SWAT3_INVALID_SOCK;
  n->lan_fd = SWAT3_INVALID_SOCK;
  for (int i = 0; i < SWAT3_NET_MAX_PLAYERS; i++)
    n->peer_fds[i] = SWAT3_INVALID_SOCK;
  return n;
}

static uint32_t gen_voip_token(void)
{
  uint32_t tok = 0;
#ifdef _WIN32
  if (BCryptGenRandom(NULL, (PUCHAR)&tok, sizeof tok,
                      BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
    return 0;
#else
  static uint32_t counter;
  int fd = open("/dev/urandom", O_RDONLY);
  ssize_t got = fd >= 0 ? read(fd, &tok, sizeof tok) : -1;
  if (fd >= 0)
    close(fd);
  if (got != (ssize_t)sizeof tok) {
    uint64_t now = monotonic_ms();
    tok = (uint32_t)now ^ (uint32_t)(now >> 32) ^ (uint32_t)getpid() ^ ++counter;
  }
#endif
  if (!tok) tok = 1;
  return tok;
}

static void close_peer(struct swat3_net *n, int slot)
{
  swat3_voip_allow_slot(n->voip, (uint8_t)slot, 0, 0);
  n->peer_voip_token[slot] = 0;
  close(n->peer_fds[slot]);
  n->peer_fds[slot] = SWAT3_INVALID_SOCK;
  n->welcome_sent[slot] = 0;
}

static void close_all(struct swat3_net *n)
{
  if (SWAT3_SOCK_VALID(n->listen_fd)) {
    close(n->listen_fd);
    n->listen_fd = SWAT3_INVALID_SOCK;
  }
  for (int i = 0; i < SWAT3_NET_MAX_PLAYERS; i++) {
    if (SWAT3_SOCK_VALID(n->peer_fds[i]))
      close_peer(n, i);
    n->hello_deadline[i] = 0;
  }
  swat3_voip_close(n->voip);
  memset(n->peer_voip_token, 0, sizeof n->peer_voip_token);
  n->my_voip_token = 0;
  n->voip = NULL;
  n->voip_tried = 0;
  n->mode = SWAT3_NET_OFF;
  n->lan_advertised = 0;
  n->assigned_slot = 0;
  n->bound_port = 0;
  n->input_buffer = 0;
  n->host_input_index = 0;
  memset(n->host_inputs, 0, sizeof n->host_inputs);
  n->client_input_frame = 0;
  n->welcomed = 0;
  n->redeploy_requested = 0;
  n->expect_scene_ready = 0;
  n->restoring_peers = 0;
  n->restore_deadline = 0;
  n->host_snap_len = 0;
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
  swat3_net_lan_close_listener(n->lan_fd);
  free(n);
}

int swat3_net_host(struct swat3_net *n, uint16_t tcp_port, int max_players,
                   enum swat3_mp_gamemode gamemode, const char *map_name)
{
  return swat3_net_host_buffered(n, tcp_port, max_players, gamemode, map_name, 0);
}

int swat3_net_host_buffered(struct swat3_net *n, uint16_t tcp_port, int max_players,
                            enum swat3_mp_gamemode gamemode, const char *map_name,
                            unsigned input_buffer)
{
  if (!n || input_buffer > SWAT3_NET_MAX_INPUT_BUFFER)
    return -1;
  close_all(n);
  if (max_players < 2) max_players = 2;
  if (gamemode == SWAT3_MP_VIP_ESCORT && max_players < 3) max_players = 3;
  if (max_players > SWAT3_NET_MAX_PLAYERS) max_players = SWAT3_NET_MAX_PLAYERS;

#ifdef _WIN32
  if (!winsock_ready())
    return -1;
#endif
  swat3_sock_t fd = socket(AF_INET, SOCK_STREAM, 0);
  if (!SWAT3_SOCK_VALID(fd))
    return -1;
  int one = 1;
#ifdef _WIN32
  if (setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&one, sizeof one) != 0) {
    close(fd);
    return -1;
  }
#else
  (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof one);
#endif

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

#ifdef _WIN32
  u_long mode = 1;
  (void)ioctlsocket(fd, FIONBIO, &mode);
#else
  int flags = fcntl(fd, F_GETFL, 0);
  if (flags >= 0)
    (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
#endif

  n->listen_fd = fd;
  n->mode = SWAT3_NET_HOST;
  n->assigned_slot = 0;
  n->gamemode = gamemode;
  n->max_players = max_players;
  n->input_buffer = input_buffer;
  swat3_net_set_host_map(n, map_name ? map_name : "MissionA");
  return 0;
}

static int connect_peer(swat3_sock_t fd, const struct sockaddr_in *addr)
{
#ifdef _WIN32
  u_long mode = 1;
  if (ioctlsocket(fd, FIONBIO, &mode) != 0)
    return -1;
#else
  const int flags = fcntl(fd, F_GETFL, 0);
  if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
    return -1;
#endif
  if (connect(fd, (const struct sockaddr *)addr, sizeof *addr) != 0) {
    if (!SOCKET_ERROR_IS(EINPROGRESS) && !SOCKET_ERROR_IS(EINTR))
      return SOCKET_ERROR_IS(ETIMEDOUT) ? SWAT3_NET_TIMED_OUT : -1;
    struct pollfd ready = { .fd = fd, .events = POLLOUT };
    int result = poll(&ready, 1, 1000);
    if (result <= 0)
      return result == 0 ? SWAT3_NET_TIMED_OUT : -1;
    int error = 0;
    socklen_t len = sizeof error;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, (char *)&error, &len) != 0)
      return -1;
    if (error)
      #ifdef _WIN32
      return error == WSAETIMEDOUT ? SWAT3_NET_TIMED_OUT : -1;
#else
      return error == ETIMEDOUT ? SWAT3_NET_TIMED_OUT : -1;
#endif
  }
#ifdef _WIN32
  mode = 0;
  return ioctlsocket(fd, FIONBIO, &mode);
#else
  return fcntl(fd, F_SETFL, flags);
#endif
}

int swat3_net_parse_port(const char *text, uint16_t *port)
{
  if (!text || !port)
    return -1;
  const size_t count = strlen(text);
  if (!count || count > 5)
    return -1;
  uint32_t value = 0;
  for (size_t i = 0; i < count; i++) {
    if (text[i] < '0' || text[i] > '9')
      return -1;
    value = value * 10u + (uint32_t)(text[i] - '0');
  }
  if (value == 0 || value > UINT16_MAX)
    return -1;
  *port = (uint16_t)value;
  return 0;
}

int swat3_net_parse_endpoint(const char *text, char ip[SWAT3_NET_IPV4_TEXT], uint16_t *port)
{
  if (!text || !ip || !port)
    return -1;

  const char *separator = strchr(text, ':');
  const size_t address_len = separator ? (size_t)(separator - text) : strlen(text);
  char address[SWAT3_NET_IPV4_TEXT];
  if (!address_len || address_len >= sizeof address)
    return -1;
  memcpy(address, text, address_len);
  address[address_len] = '\0';
  struct in_addr parsed;
  if (inet_pton(AF_INET, address, &parsed) != 1)
    return -1;

  uint16_t value = SWAT3_NET_DEFAULT_PORT;
  if (separator && swat3_net_parse_port(separator + 1, &value) != 0)
    return -1;

  memcpy(ip, address, address_len + 1);
  *port = value;
  return 0;
}

int swat3_net_join(struct swat3_net *n, const char *host_ip, uint16_t tcp_port)
{
  if (!n || !host_ip || tcp_port == 0)
    return -1;
  close_all(n);

#ifdef _WIN32
  if (!winsock_ready())
    return -1;
#endif
  swat3_sock_t fd = socket(AF_INET, SOCK_STREAM, 0);
  if (!SWAT3_SOCK_VALID(fd))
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
  const int result = connect_peer(fd, &addr);
  if (result != 0) {
    close(fd);
    return result;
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

static void allow_voice_peer(struct swat3_net *n, int slot)
{
  if (!n->voip || !SWAT3_SOCK_VALID(n->peer_fds[slot]))
    return;
  if (!n->peer_voip_token[slot])
    n->peer_voip_token[slot] = gen_voip_token();
  struct sockaddr_in addr;
  socklen_t len = sizeof addr;
  if (getpeername(n->peer_fds[slot], (struct sockaddr *)&addr, &len) == 0 &&
      addr.sin_family == AF_INET)
    swat3_voip_allow_slot(n->voip, (uint8_t)slot, addr.sin_addr.s_addr,
                          n->peer_voip_token[slot]);
}

struct swat3_voip *swat3_net_voice(struct swat3_net *n, int enabled)
{
  if (!n)
    return NULL;
  if (!enabled) {
    swat3_voip_close(n->voip);
    n->voip = NULL;
    n->voip_tried = 0;
    return NULL;
  }
  if (n->voip_tried || n->mode == SWAT3_NET_OFF ||
      (n->mode == SWAT3_NET_CLIENT && (!n->welcomed || !n->my_voip_token)))
    return n->voip;

  n->voip_tried = 1;
  if (n->bound_port < UINT16_MAX) {
    const uint16_t port = (uint16_t)(n->bound_port + 1u);
    if (n->mode == SWAT3_NET_HOST) {
      n->voip = swat3_voip_open(port, (uint8_t)n->assigned_slot, NULL, 1);
      for (int s = 1; s < n->max_players; s++)
        allow_voice_peer(n, s);
    } else {
      struct sockaddr_in addr;
      socklen_t len = sizeof addr;
      char ip[SWAT3_NET_IPV4_TEXT];
      if (getpeername(n->peer_fds[0], (struct sockaddr *)&addr, &len) == 0 &&
          inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof ip))
        n->voip = swat3_voip_open(port, (uint8_t)n->assigned_slot, ip, 0);
      if (n->voip)
        swat3_voip_set_token(n->voip, n->my_voip_token);
    }
  }
  if (!n->voip)
    swat3_log(SWAT3_LOG_WARN, "voip", "voice unavailable for session on TCP port %u",
              (unsigned)n->bound_port);
  return n->voip;
}

enum swat3_mp_gamemode swat3_net_gamemode(const struct swat3_net *n)
{
  return n ? n->gamemode : SWAT3_MP_COOP;
}

const char *swat3_net_gamemode_name(enum swat3_mp_gamemode mode)
{
  switch (mode) {
  case SWAT3_MP_TEAM_COOP:          return "Team Co-op";
  case SWAT3_MP_DEATHMATCH:         return "Deathmatch";
  case SWAT3_MP_TEAM_DEATHMATCH:    return "Team DM";
  case SWAT3_MP_LAST_MAN_STANDING:  return "Last Man Standing";
  case SWAT3_MP_BARRICADED_SUSPECTS: return "Barricaded Suspects";
  case SWAT3_MP_VIP_ESCORT:         return "VIP Escort";
  case SWAT3_MP_RAPID_DEPLOYMENT:   return "Rapid Deployment";
  case SWAT3_MP_SMASH_AND_GRAB:     return "Smash & Grab";
  case SWAT3_MP_COOP:
  default:                          return "Co-op";
  }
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
    if (SWAT3_SOCK_VALID(n->peer_fds[i]) && !n->hello_deadline[i])
      c++;
  }
  return c;
}

int swat3_net_host_capacity(const struct swat3_net *n)
{
  return n && n->mode == SWAT3_NET_HOST ? n->max_players : 0;
}

void swat3_net_set_host_map(struct swat3_net *n, const char *map)
{
  if (!n || n->mode != SWAT3_NET_HOST || !map || !strcmp(n->map_name, map))
    return;
  snprintf(n->map_name, sizeof n->map_name, "%s", map);
  n->lan_advertised = 0;
}

int swat3_net_request_redeploy(struct swat3_net *n)
{
  if (!n || n->mode != SWAT3_NET_HOST || !n->host_snap_len)
    return -1;
  n->redeploy_requested = 1;
  return 0;
}

void swat3_net_set_host_snapshot(struct swat3_net *n, const void *snap, size_t len)
{
  if (!n || !snap || len == 0 || len > SWAT3_NET_MAX_SNAP)
    return;
  memcpy(n->host_snap, snap, len);
  n->host_snap_len = len;
}

static int take_join_snapshot(struct swat3_net *n, void *out_snap, size_t cap,
                              size_t *length, int exact)
{
  *length = 0;
  if (!n || !out_snap || !n->has_join_snap)
    return 0;
  const size_t size = n->join_snap_len;
  n->has_join_snap = 0;
  n->join_snap_len = 0;
  if (size > cap || (exact && size != cap))
    return -1;
  memcpy(out_snap, n->join_snap, size);
  *length = size;
  return 1;
}

int swat3_net_pop_join_snapshot(struct swat3_net *n, void *out_snap, size_t cap)
{
  size_t unused;
  return take_join_snapshot(n, out_snap, cap, &unused, 1);
}

int swat3_net_take_join_snapshot(struct swat3_net *n, void *out_snap, size_t cap, size_t *length)
{
  return length ? take_join_snapshot(n, out_snap, cap, length, 0) : -1;
}

/* Co-op protocol v13 adds world_snap to the snapshot.
 * v15 adds slot_melee_cooldown[10] to the snapshot; v16 adds a VOIP token.
 * v17 widens world_snap to 256 entities and adds SWAT 4/Stetchkov MP objective state.
 * Both peers must identify their version before
 * exchanging gameplay input. A neutral hello uses the existing packet size
 * so even a legacy host never interprets new action bits.
 * Client packet: 28 bytes [u64 tick, peer frame or hello, u32 actions, f32 mx, my, ldx, ldy]
 * Welcome hdr:   20 bytes [u32 version, u32 slot, u32 snap_len, u32 input buffer, u32 voip_token] + snapshot
 * Frame packet:  220 bytes [u64 tickno, u32 mask, u64 hash, 10 * 20B slots]
 */
#define WIRE_CLIENT_HELLO  UINT64_C(0x5357415433430011)
#define WIRE_MAGIC_WELCOME UINT32_C(0x53573341)
#define WIRE_CLIENT_LEN    28u
#define WIRE_WELCOME_LEN   20u
#define WIRE_FRAME_LEN     (20u + SWAT3_NET_MAX_PLAYERS * 20u)
/* On the frame accompanying a welcome, give existing peers advance notice
 * that the host may spend the next tick waiting for scene restoration. */
#define WIRE_SCENE_RESTORE (UINT32_C(1) << 31)
/* The next exchange starts with a neutral hello on the same connection. */
#define WIRE_REDEPLOY (UINT32_C(1) << 30)

/* New sockets may still be starting their renderer or loading a mission.
 * Read only once their complete hello has arrived. A partial hello or a
 * vanished client must not delay the active squad's lockstep frame. */
static int pending_hello_ready(swat3_sock_t fd, uint64_t deadline, uint64_t probe_until)
{
  char bytes[WIRE_CLIENT_LEN];
#ifdef _WIN32
  u_long mode = 1;
  if (ioctlsocket(fd, FIONBIO, &mode) != 0)
    return -1;
#endif
  ssize_t len = recv(fd, bytes, sizeof bytes, MSG_PEEK | MSG_DONTWAIT);
#ifdef _WIN32
  int recv_error = len < 0 ? WSAGetLastError() : 0;
  mode = 0;
  if (ioctlsocket(fd, FIONBIO, &mode) != 0)
    return -1;
  if (len < 0)
    WSASetLastError(recv_error);
#endif
  if (len < 0 && (SOCKET_ERROR_IS(EWOULDBLOCK) || SOCKET_ERROR_IS(EAGAIN)) && probe_until) {
    const uint64_t now = monotonic_ms();
    struct pollfd ready = {.fd = fd, .events = POLLIN};
    if (now < probe_until && poll(&ready, 1, (int)(probe_until - now)) > 0)
      len = recv(fd, bytes, sizeof bytes, MSG_PEEK | MSG_DONTWAIT);
    else
      return 0;
  }
  if (len == (ssize_t)sizeof bytes)
    return 1;
  if (len == 0 || (len < 0 && !SOCKET_ERROR_IS(EWOULDBLOCK) && !SOCKET_ERROR_IS(EAGAIN) && !SOCKET_ERROR_IS(EINTR)))
    return -1;
  return monotonic_ms() < deadline ? 0 : -1;
}

int swat3_net_client_send(struct swat3_net *n, uint64_t tickno,
                          const struct swat3_input_state *local_in)
{
  if (!n || !local_in || n->mode != SWAT3_NET_CLIENT || !SWAT3_SOCK_VALID(n->peer_fds[0]))
    return -1;
  uint8_t buf[WIRE_CLIENT_LEN];
  memset(buf, 0, sizeof buf);
  if (n->welcomed) {
    const uint64_t frame = n->input_buffer ? ++n->client_input_frame + n->input_buffer : tickno;
    wr_u64(buf + 0, frame);
    wr_u32(buf + 8, local_in->actions);
    wr_f32(buf + 12, local_in->move_x);
    wr_f32(buf + 16, local_in->move_y);
    wr_f32(buf + 20, local_in->look_dx);
    wr_f32(buf + 24, local_in->look_dy);
  } else {
    wr_u64(buf + 0, WIRE_CLIENT_HELLO);
  }
  if (write_all(n->peer_fds[0], buf, sizeof buf) != 0) {
    close_all(n);
    return -1;
  }
  return 0;
}

int swat3_net_client_recv(struct swat3_net *n, struct swat3_net_frame *out_frame)
{
  if (!n || !out_frame || n->mode != SWAT3_NET_CLIENT || !SWAT3_SOCK_VALID(n->peer_fds[0]))
    return -1;
  swat3_sock_t fd = n->peer_fds[0];
  const uint64_t deadline = monotonic_ms() +
      (n->expect_scene_ready ? RESTORING_HOST_WAIT_MS : CLIENT_FRAME_WAIT_MS);

  if (!n->welcomed) {
    uint8_t whdr[WIRE_WELCOME_LEN];
    const int result = read_all_before(fd, whdr, sizeof whdr, deadline);
    if (result != 0) {
      close_all(n);
      return result;
    }
    if (rd_u32(whdr + 0) != WIRE_MAGIC_WELCOME) {
      close_all(n);
      return SWAT3_NET_VERSION_MISMATCH;
    }
    uint32_t slot = rd_u32(whdr + 4);
    uint32_t slen = rd_u32(whdr + 8);
    const uint32_t buffer = rd_u32(whdr + 12);
    n->my_voip_token = rd_u32(whdr + 16);
    if (!slot || slot >= SWAT3_NET_MAX_PLAYERS || slen > SWAT3_NET_MAX_SNAP ||
        buffer > SWAT3_NET_MAX_INPUT_BUFFER || !n->my_voip_token) {
      close_all(n);
      return -1;
    }
    if (slen > 0) {
      const int snapshot_result = read_all_before(fd, n->join_snap, slen, deadline);
      if (snapshot_result != 0) {
        close_all(n);
        return snapshot_result;
      }
      n->join_snap_len = slen;
      n->has_join_snap = 1;
    }
    n->assigned_slot = (int)slot;
    n->input_buffer = buffer;
    n->client_input_frame = 0;
    n->welcomed = 1;
  }

  uint8_t fbuf[WIRE_FRAME_LEN];
  const int result = read_all_before(fd, fbuf, sizeof fbuf, deadline);
  if (result != 0) {
    close_all(n);
    return result;
  }
  memset(out_frame, 0, sizeof *out_frame);
  out_frame->tickno = rd_u64(fbuf + 0);
  const uint32_t mask = rd_u32(fbuf + 8);
  n->expect_scene_ready = (mask & WIRE_SCENE_RESTORE) != 0;
  out_frame->active_mask = mask & ~(WIRE_SCENE_RESTORE | WIRE_REDEPLOY);
  out_frame->redeploy = (mask & WIRE_REDEPLOY) != 0;
  if (out_frame->redeploy)
    n->welcomed = 0;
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
    uint32_t accepted = 0;
    /* A refilling accept queue must not delay the active squad's tick. */
    for (int attempt = 1; attempt < SWAT3_NET_MAX_PLAYERS && SWAT3_SOCK_VALID(n->listen_fd); attempt++) {
      swat3_sock_t cfd = accept(n->listen_fd, NULL, NULL);
      if (!SWAT3_SOCK_VALID(cfd))
        break;
      /* A peer can inherit the nonblocking listener on BSD. The
       * lockstep reads and writes use blocking I/O with timeouts. */
#ifdef _WIN32
      u_long mode = 0;
      if (ioctlsocket(cfd, FIONBIO, &mode) != 0) {
#else
      int flags = fcntl(cfd, F_GETFL, 0);
      if (flags < 0 || ((flags & O_NONBLOCK) &&
                        fcntl(cfd, F_SETFL, flags & ~O_NONBLOCK) < 0)) {
#endif
        close(cfd);
        continue;
      }
      configure_peer_sock(cfd);
      int placed = 0;
      for (int s = 1; s < n->max_players; s++) {
        if (!SWAT3_SOCK_VALID(n->peer_fds[s])) {
          n->peer_fds[s] = cfd;
          n->peer_voip_token[s] = gen_voip_token();
          allow_voice_peer(n, s);
          n->welcome_sent[s] = 0;
          n->hello_deadline[s] = monotonic_ms() + CLIENT_HELLO_WAIT_MS;
          n->peer_frame[s] = 0;
          n->stale_inputs[s] = 0;
          accepted |= 1u << s;
          placed = 1;
          break;
        }
      }
      if (!placed)
        close(cfd);
    }

    out_frame->active_mask = 1u;
    if (n->input_buffer) {
      n->host_inputs[n->host_input_index] = my_slot;
      n->host_input_index = (n->host_input_index + 1) % (n->input_buffer + 1);
      out_frame->slots[0] = n->host_inputs[n->host_input_index];
    } else {
      out_frame->slots[0] = my_slot;
    }
    out_frame->redeploy = n->redeploy_requested;
    n->redeploy_requested = 0;

    /* All peers share one tick deadline. A later socket can still supply an
     * input already queued by the time an earlier peer times out. */
    const uint64_t now = monotonic_ms();
    const uint64_t tick_deadline = now + HOST_INPUT_WAIT_MS;
    /* One short shared probe handles hellos already on the way when
     * accept completes. Later frames never wait on these sockets. */
    const uint64_t probe_until = now + NEW_SOCKET_PROBE_MS;
    const uint32_t restoring = n->restoring_peers;
    n->restoring_peers = 0;
    for (int s = 1; s < n->max_players; s++) {
      swat3_sock_t fd = n->peer_fds[s];
      if (!SWAT3_SOCK_VALID(fd))
        continue;
      if (n->hello_deadline[s]) {
        const uint64_t probe = (accepted & (1u << s)) ? probe_until : 0;
        const int ready = pending_hello_ready(fd, n->hello_deadline[s], probe);
        if (ready <= 0) {
          if (ready < 0)
            close_peer(n, s);
          continue;
        }
        n->hello_deadline[s] = 0;
      }
      uint8_t cbuf[WIRE_CLIENT_LEN];
      const uint32_t bit = 1u << s;
      const uint64_t deadline = (restoring & bit) && n->restore_deadline > tick_deadline
                              ? n->restore_deadline : tick_deadline;
      const int joining = !n->welcome_sent[s];
      const unsigned buffer = n->input_buffer;
      if (!joining && buffer && ++n->peer_frame[s] <= buffer) {
        /* Start this peer with neutral frames so subsequent inputs can
         * arrive ahead of the frame that will apply them. */
        out_frame->active_mask |= bit;
        n->restoring_peers |= restoring & bit;
        continue;
      }
      const uint64_t expected = joining ? WIRE_CLIENT_HELLO
                                : buffer ? n->peer_frame[s] : tickno;
      int input_result = read_all_before(fd, cbuf, sizeof cbuf, deadline);
      while (!input_result && joining && n->stale_inputs[s]) {
        /* TCP preserves the order of the old scene's queued inputs and
         * the hello for the new scene. Skip only that bounded sequence. */
        const unsigned remaining = n->stale_inputs[s];
        const uint64_t stale = n->peer_frame[s] + buffer + 1u - remaining;
        if (rd_u64(cbuf) != stale)
          break;
        n->stale_inputs[s]--;
        input_result = read_all_before(fd, cbuf, sizeof cbuf, deadline);
      }
      if (input_result != 0) {
        if (input_result == SWAT3_NET_TIMED_OUT)
          swat3_log(SWAT3_LOG_WARN, "net", "officer %d input timed out at tick %llu",
                    s + 1, (unsigned long long)tickno);
        close_peer(n, s);
        continue;
      }
      if (rd_u64(cbuf + 0) != expected) {
        close_peer(n, s);
        continue;
      }
      if (joining) {
        uint8_t whdr[WIRE_WELCOME_LEN];
        wr_u32(whdr + 0, WIRE_MAGIC_WELCOME);
        wr_u32(whdr + 4, (uint32_t)s);
        wr_u32(whdr + 8, (uint32_t)n->host_snap_len);
        wr_u32(whdr + 12, buffer);
        wr_u32(whdr + 16, n->peer_voip_token[s]);
        if (write_all(fd, whdr, sizeof whdr) != 0 ||
            (n->host_snap_len > 0 &&
             write_all(fd, n->host_snap, n->host_snap_len) != 0)) {
          close_peer(n, s);
          continue;
        }
        n->welcome_sent[s] = 1;
        n->peer_frame[s] = 0;
        n->stale_inputs[s] = 0;
        if (n->host_snap_len)
          n->restoring_peers |= bit;
      }

      out_frame->active_mask |= bit;
      if (joining)
        continue;
      out_frame->slots[s].actions = rd_u32(cbuf + 8);
      out_frame->slots[s].move_x  = rd_f32(cbuf + 12);
      out_frame->slots[s].move_y  = rd_f32(cbuf + 16);
      out_frame->slots[s].look_dx = rd_f32(cbuf + 20);
      out_frame->slots[s].look_dy = rd_f32(cbuf + 24);
    }

    uint8_t fbuf[WIRE_FRAME_LEN];
    memset(fbuf, 0, sizeof fbuf);
    wr_u64(fbuf + 0, out_frame->tickno);
    if (out_frame->redeploy)
      n->restoring_peers |= out_frame->active_mask & ~1u;
    const uint32_t restore = n->restoring_peers ? WIRE_SCENE_RESTORE : 0;
    n->restore_deadline = restore ? monotonic_ms() + SCENE_RESTORE_MS : 0;
    const uint32_t redeploy = out_frame->redeploy ? WIRE_REDEPLOY : 0;
    wr_u32(fbuf + 8, out_frame->active_mask | restore | redeploy);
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
      swat3_sock_t fd = n->peer_fds[s];
      if (!SWAT3_SOCK_VALID(fd) || n->hello_deadline[s])
        continue;
      if (write_all(fd, fbuf, sizeof fbuf) != 0) {
        close_peer(n, s);
        n->restoring_peers &= ~(1u << s);
      } else if (out_frame->redeploy) {
        n->welcome_sent[s] = 0;
        n->stale_inputs[s] = n->peer_frame[s] < n->input_buffer
                           ? (unsigned)n->peer_frame[s] : n->input_buffer;
      }
    }
    if (out_frame->redeploy) {
      n->host_input_index = 0;
      memset(n->host_inputs, 0, sizeof n->host_inputs);
    }
    return 0;
  }

  if (swat3_net_client_send(n, tickno, local_in) != 0)
    return -1;
  return swat3_net_client_recv(n, out_frame);
}

static int send_lan_subnet_beacons(swat3_sock_t fd, struct sockaddr_in dst,
                                  const void *data, size_t length)
{
#ifdef _WIN32
  INTERFACE_INFO list[64];
  DWORD bytes = 0;
  if (WSAIoctl(fd, SIO_GET_INTERFACE_LIST, NULL, 0, list, sizeof list,
               &bytes, NULL, NULL) != 0)
    return 0;
  int sent = 0;
  const u_long usable = IFF_UP | IFF_BROADCAST;
  for (size_t i = 0; i < bytes / sizeof list[0]; i++) {
    const INTERFACE_INFO *iface = &list[i];
    if ((iface->iiFlags & (usable | IFF_LOOPBACK)) != usable ||
        iface->iiAddress.AddressIn.sin_family != AF_INET ||
        iface->iiNetmask.AddressIn.sin_family != AF_INET)
      continue;
    const uint32_t addr = ntohl(iface->iiAddress.AddressIn.sin_addr.s_addr);
    const uint32_t mask = ntohl(iface->iiNetmask.AddressIn.sin_addr.s_addr);
    const uint32_t host_bits = ~mask;
    if (!addr || !mask || !host_bits || (host_bits & (host_bits + 1u)))
      continue;
    dst.sin_addr.s_addr = htonl(addr | host_bits);
    if (sendto(fd, data, (int)length, 0, (struct sockaddr *)&dst, sizeof dst) == (int)length)
      sent = 1;
  }
  return sent;
#else
  struct ifaddrs *interfaces;
  if (getifaddrs(&interfaces) != 0)
    return 0;
  int sent = 0;
  const unsigned usable = IFF_UP | IFF_RUNNING | IFF_BROADCAST;
  for (const struct ifaddrs *iface = interfaces; iface; iface = iface->ifa_next) {
    if ((iface->ifa_flags & (usable | IFF_LOOPBACK)) != usable ||
        !iface->ifa_addr || iface->ifa_addr->sa_family != AF_INET ||
        !iface->ifa_broadaddr || iface->ifa_broadaddr->sa_family != AF_INET)
      continue;
    const struct sockaddr_in *broadcast = (const struct sockaddr_in *)iface->ifa_broadaddr;
    if (broadcast->sin_addr.s_addr == htonl(INADDR_ANY))
      continue;
    dst.sin_addr = broadcast->sin_addr;
    if (sendto(fd, data, length, 0, (struct sockaddr *)&dst, sizeof dst) == (ssize_t)length)
      sent = 1;
  }
  freeifaddrs(interfaces);
  return sent;
#endif
}

int swat3_net_lan_send_beacon(uint16_t udp_port,
                              const struct swat3_net_lan_beacon *b)
{
  if (!b)
    return -1;
#ifdef _WIN32
  if (!winsock_ready())
    return -1;
#endif
  swat3_sock_t s = socket(AF_INET, SOCK_DGRAM, 0);
  if (!SWAT3_SOCK_VALID(s))
    return -1;
  int one = 1;
#ifdef _WIN32
  (void)setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *)&one, sizeof one);
#else
  (void)setsockopt(s, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
#endif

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
#ifdef _WIN32
  int sent = sendto(s, (const char *)wire, sizeof wire, 0, (struct sockaddr *)&dst, sizeof dst) == (ssize_t)sizeof wire;
#else
  int sent = sendto(s, wire, sizeof wire, 0, (struct sockaddr *)&dst, sizeof dst) == (ssize_t)sizeof wire;
#endif
  /* A LAN can be reachable even without a route to the limited broadcast,
   * and Docker/virtual bridges can mark IFF_RUNNING while dropping local
   * broadcast frames, so always mirror a copy to loopback as well. */
  if (!sent)
    sent = send_lan_subnet_beacons(s, dst, wire, sizeof wire);
  dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
#ifdef _WIN32
  if (sendto(s, (const char *)wire, sizeof wire, 0, (struct sockaddr *)&dst, sizeof dst) == (ssize_t)sizeof wire)
#else
  if (sendto(s, wire, sizeof wire, 0, (struct sockaddr *)&dst, sizeof dst) == (ssize_t)sizeof wire)
#endif
    sent = 1;
  close(s);
  return sent ? 0 : -1;
}

swat3_sock_t swat3_net_lan_open_listener(uint16_t udp_port)
{
#ifdef _WIN32
  if (!winsock_ready())
    return SWAT3_INVALID_SOCK;
#endif
  swat3_sock_t s = socket(AF_INET, SOCK_DGRAM, 0);
  if (!SWAT3_SOCK_VALID(s))
    return SWAT3_INVALID_SOCK;
  int one = 1;
#ifdef _WIN32
  (void)setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof one);
#else
  (void)setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#endif
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof addr);
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(udp_port ? udp_port : SWAT3_NET_LAN_PORT);
  if (bind(s, (struct sockaddr *)&addr, sizeof addr) != 0) {
    close(s);
    return SWAT3_INVALID_SOCK;
  }
#ifdef _WIN32
  u_long mode = 1;
  if (ioctlsocket(s, FIONBIO, &mode) != 0) {
#else
  int flags = fcntl(s, F_GETFL, 0);
  if (flags < 0 || fcntl(s, F_SETFL, flags | O_NONBLOCK) < 0) {
#endif
    close(s);
    return SWAT3_INVALID_SOCK;
  }
  return s;
}

int swat3_net_lan_recv_beacon(swat3_sock_t udp_sock, struct swat3_net_lan_beacon *out,
                              char *out_ip, size_t ip_cap)
{
  if (!SWAT3_SOCK_VALID(udp_sock) || !out)
    return -1;
  /* An extra byte distinguishes an oversized datagram from an exact match. */
  uint8_t wire[70];
  struct sockaddr_in src;
  socklen_t slen = sizeof src;
#ifdef _WIN32
  ssize_t n = recvfrom(udp_sock, (char *)wire, sizeof wire, 0,
                       (struct sockaddr *)&src, &slen);
#else
  ssize_t n = recvfrom(udp_sock, wire, sizeof wire, 0,
                       (struct sockaddr *)&src, &slen);
#endif
  if (n < 0) {
#ifdef _WIN32
    if (WSAGetLastError() == WSAEMSGSIZE)
      return -2;
#endif
    return -1;
  }
  if (n != 69)
    return -2;
  memset(out, 0, sizeof *out);
  memcpy(out->server_name, wire + 0, 31);
  memcpy(out->map_name, wire + 32, 31);
  out->tcp_port = (uint16_t)wire[64] | ((uint16_t)wire[65] << 8);
  out->cur_players = wire[66];
  out->max_players = wire[67];
  out->gamemode = wire[68];
  if (out->tcp_port == 0 || out->cur_players == 0 || out->max_players < 2 ||
      out->max_players > SWAT3_NET_MAX_PLAYERS || out->cur_players > out->max_players ||
      out->gamemode >= SWAT3_MP_MODE_COUNT)
    return -2;
  if (out_ip && ip_cap > 0 &&
      !inet_ntop(AF_INET, &src.sin_addr, out_ip, (socklen_t)ip_cap))
    return -2;
  return 0;
}

void swat3_net_lan_close_listener(swat3_sock_t udp_sock)
{
  if (SWAT3_SOCK_VALID(udp_sock))
    close(udp_sock);
}

enum {
  LAN_ANNOUNCE_MS = 1000,
  LAN_EXPIRE_MS = 4000,
  LAN_READ_LIMIT = 32
};

static void lan_announce(struct swat3_net *n, uint16_t port, uint32_t now_ms)
{
  if (n->lan_advertised && now_ms - n->lan_last_advertisement_ms < LAN_ANNOUNCE_MS)
    return;
  n->lan_advertised = 1;
  n->lan_last_advertisement_ms = now_ms;

  struct swat3_net_lan_beacon beacon = {0};
  snprintf(beacon.server_name, sizeof beacon.server_name, "SWAT3 %s",
           swat3_net_gamemode_name(n->gamemode));
  snprintf(beacon.map_name, sizeof beacon.map_name, "%s", n->map_name);
  beacon.tcp_port = n->bound_port;
  beacon.cur_players = (uint8_t)(swat3_net_connected_peers(n) + 1);
  beacon.max_players = (uint8_t)n->max_players;
  beacon.gamemode = (uint8_t)n->gamemode;
  (void)swat3_net_lan_send_beacon(port, &beacon);
}

static int is_local_ipv4(const char *ip)
{
  if (!ip || !*ip)
    return 0;
  if (!strcmp(ip, "127.0.0.1"))
    return 1;
  struct in_addr addr;
  if (inet_pton(AF_INET, ip, &addr) != 1)
    return 0;
#ifdef _WIN32
  if ((ntohl(addr.s_addr) >> 24) == 127)
    return 1;
  char hostname[256];
  if (gethostname(hostname, sizeof hostname) != 0)
    return 0;
  const struct hostent *host = gethostbyname(hostname);
  if (!host || host->h_addrtype != AF_INET || host->h_length != sizeof addr)
    return 0;
  for (char **address = host->h_addr_list; *address; address++)
    if (memcmp(*address, &addr, sizeof addr) == 0)
      return 1;
  return 0;
#else
  struct ifaddrs *interfaces = NULL;
  if (getifaddrs(&interfaces) != 0)
    return 0;
  int match = 0;
  for (const struct ifaddrs *iface = interfaces; iface; iface = iface->ifa_next) {
    if (!(iface->ifa_flags & IFF_UP) || !iface->ifa_addr ||
        iface->ifa_addr->sa_family != AF_INET)
      continue;
    const struct sockaddr_in *sa = (const struct sockaddr_in *)iface->ifa_addr;
    if (sa->sin_addr.s_addr == addr.s_addr) {
      match = 1;
      break;
    }
  }
  freeifaddrs(interfaces);
  return match;
#endif
}

static int lan_update_host(struct swat3_net *n, const struct swat3_net_lan_host *incoming)
{
  for (size_t i = 0; i < n->lan_count; i++) {
    struct swat3_net_lan_host *host = &n->lan_hosts[i];
    if (host->beacon.tcp_port != incoming->beacon.tcp_port)
      continue;
    const int same_ip = !strcmp(host->ip, incoming->ip);
    if (!same_ip && !(is_local_ipv4(host->ip) && is_local_ipv4(incoming->ip)))
      continue;
    const struct swat3_net_lan_beacon *latest = &incoming->beacon;
    const int changed = host->beacon.cur_players != latest->cur_players ||
                        host->beacon.max_players != latest->max_players ||
                        host->beacon.gamemode != latest->gamemode ||
                        strcmp(host->beacon.server_name, latest->server_name) ||
                        strcmp(host->beacon.map_name, latest->map_name);
    char kept_ip[SWAT3_NET_IPV4_TEXT];
    const int keep_existing_ip = !same_ip && strcmp(host->ip, "127.0.0.1") != 0;
    if (keep_existing_ip)
      snprintf(kept_ip, sizeof kept_ip, "%s", host->ip);
    *host = *incoming;
    if (keep_existing_ip)
      snprintf(host->ip, sizeof host->ip, "%s", kept_ip);
    return changed;
  }
  if (n->lan_count == SWAT3_NET_LAN_MAX_HOSTS)
    return 0;
  n->lan_hosts[n->lan_count++] = *incoming;
  return 1;
}

int swat3_net_lan_poll(struct swat3_net *n, int browse, uint16_t udp_port, uint32_t now_ms)
{
  if (!n)
    return 0;
  if (n->mode == SWAT3_NET_HOST)
    lan_announce(n, udp_port, now_ms);
  if (!browse || n->mode != SWAT3_NET_OFF) {
    const int changed = SWAT3_SOCK_VALID(n->lan_fd) || n->lan_count > 0;
    swat3_net_lan_close_listener(n->lan_fd);
    n->lan_fd = SWAT3_INVALID_SOCK;
    n->lan_count = 0;
    n->lan_listener_tried = 0;
    return changed;
  }

  int changed = 0;
  if (!SWAT3_SOCK_VALID(n->lan_fd) && (!n->lan_listener_tried ||
      now_ms - n->lan_last_attempt_ms >= LAN_ANNOUNCE_MS)) {
    n->lan_listener_tried = 1;
    n->lan_last_attempt_ms = now_ms;
    n->lan_fd = swat3_net_lan_open_listener(udp_port);
    changed = SWAT3_SOCK_VALID(n->lan_fd);
  }
  if (!SWAT3_SOCK_VALID(n->lan_fd))
    return changed;

  size_t kept = 0;
  for (size_t i = 0; i < n->lan_count; i++) {
    if (now_ms - n->lan_hosts[i].last_seen_ms < LAN_EXPIRE_MS)
      n->lan_hosts[kept++] = n->lan_hosts[i];
  }
  changed |= kept != n->lan_count;
  n->lan_count = kept;

  for (int i = 0; i < LAN_READ_LIMIT; i++) {
    struct swat3_net_lan_host host = {0};
    const int result = swat3_net_lan_recv_beacon(n->lan_fd, &host.beacon, host.ip, sizeof host.ip);
    if (result == -1)
      break;
    if (result == 0) {
      host.last_seen_ms = now_ms;
      changed |= lan_update_host(n, &host);
    }
  }
  return changed;
}

const struct swat3_net_lan_host *swat3_net_lan_hosts(const struct swat3_net *n, size_t *count)
{
  if (count)
    *count = n ? n->lan_count : 0;
  return n ? n->lan_hosts : NULL;
}

int swat3_net_lan_listening(const struct swat3_net *n)
{
  return n && SWAT3_SOCK_VALID(n->lan_fd);
}
