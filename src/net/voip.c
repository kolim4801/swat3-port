/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "net/voip.h"
#include "net/net.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <process.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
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
#define send(s, b, n, f) send((s), (const char *)(b), (int)(n), (f))
#define sendto(s, b, n, f, a, l) sendto((s), (const char *)(b), (int)(n), (f), (a), (l))
#define recvfrom(s, b, n, f, a, l) recvfrom((s), (char *)(b), (int)(n), (f), (a), (l))
#define ssize_t int
#define socklen_t int
#endif


enum {
  HEADER_SIZE = 12,
  FLAG_REGISTER = 1,
  POLL_LIMIT = 32,
  REGISTER_INTERVAL_MS = 1000,
  PEER_TIMEOUT_MS = 5000
};

struct swat3_voip {
#ifdef _WIN32
  SOCKET fd;
#else
  int fd;
#endif
  int is_host;
  uint8_t slot;
  uint16_t seq;
  uint32_t token;
  uint32_t next_epoch;
  uint32_t peer_epoch[SWAT3_NET_MAX_PLAYERS];
  uint32_t last_stream_id[SWAT3_NET_MAX_PLAYERS];
  uint64_t last_seen_ms[SWAT3_NET_MAX_PLAYERS];
  uint64_t next_register_ms;
  struct sockaddr_in peer_addr;
  uint32_t allowed_ip[SWAT3_NET_MAX_PLAYERS];
  uint32_t allowed_token[SWAT3_NET_MAX_PLAYERS];
  uint8_t seq_seen[SWAT3_NET_MAX_PLAYERS];
  uint16_t last_seq[SWAT3_NET_MAX_PLAYERS];
  struct {
    struct sockaddr_in addr;
    uint64_t expires_ms;
  } peers[SWAT3_NET_MAX_PLAYERS];
};

uint8_t swat3_voip_mulaw_encode(int16_t pcm)
{
  int magnitude = pcm < 0 ? -1 - (int)pcm : pcm;
  int biased = magnitude + 132;
  if (biased > 32767)
    biased = 32767;
  unsigned exponent = 0;
  for (int range = biased >> 7; range > 1; range >>= 1)
    exponent++;
  unsigned mantissa = ((unsigned)biased >> (exponent + 3u)) & 15u;
  unsigned sign = pcm < 0 ? 128u : 0u;
  return (uint8_t)~(sign | (exponent << 4) | mantissa);
}

int16_t swat3_voip_mulaw_decode(uint8_t code)
{
  unsigned bits = (unsigned)(uint8_t)~code;
  int magnitude = ((int)((bits & 15u) << 3) + 132) << ((bits >> 4) & 7u);
  return (int16_t)(bits & 128u ? 132 - magnitude : magnitude - 132);
}

static uint64_t now_ms(void)
{
#ifdef _WIN32
  return (uint64_t)GetTickCount64();
#else
  struct timespec now = {0};
  (void)clock_gettime(CLOCK_MONOTONIC, &now);
  return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
#endif
}

static uint32_t new_epoch(struct swat3_voip *v)
{
  if (++v->next_epoch == 0)
    ++v->next_epoch;
  return v->next_epoch;
}

static void write_id(uint8_t *packet, uint32_t id)
{
  packet[8] = (uint8_t)(id >> 24);
  packet[9] = (uint8_t)(id >> 16);
  packet[10] = (uint8_t)(id >> 8);
  packet[11] = (uint8_t)id;
}

static void write_header(struct swat3_voip *v, uint8_t *packet, uint8_t flags)
{
  memcpy(packet, "SVP1", 4);
  packet[4] = v->slot;
  packet[5] = flags;
  packet[6] = (uint8_t)(v->seq >> 8);
  packet[7] = (uint8_t)v->seq++;
  write_id(packet, v->is_host ? v->next_epoch : v->token);
}

static void register_client(struct swat3_voip *v)
{
  uint8_t packet[HEADER_SIZE];
  write_header(v, packet, FLAG_REGISTER);
  (void)send(v->fd, packet, sizeof packet, 0);
  v->next_register_ms = now_ms() + REGISTER_INTERVAL_MS;
}

struct swat3_voip *swat3_voip_open(uint16_t udp_port, uint8_t slot_id,
                                  const char *peer_ip, int is_host)
{
  if (!udp_port || slot_id >= SWAT3_NET_MAX_PLAYERS)
    return NULL;
#ifdef _WIN32
  if (!winsock_ready())
    return NULL;
#endif
  struct sockaddr_in addr = {
    .sin_family = AF_INET, .sin_port = htons(udp_port), .sin_addr.s_addr = htonl(INADDR_ANY)
  };
  if (!is_host && (!peer_ip || inet_pton(AF_INET, peer_ip, &addr.sin_addr) != 1))
    return NULL;

#ifdef _WIN32
  SOCKET fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd == INVALID_SOCKET)
#else
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0)
#endif
    return NULL;
#ifdef _WIN32
  u_long mode = 1;
  if (ioctlsocket(fd, FIONBIO, &mode) != 0 ||
#else
  int flags = fcntl(fd, F_GETFL, 0);
  if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0 ||
#endif
      (is_host ? bind(fd, (struct sockaddr *)&addr, sizeof addr)
               : connect(fd, (struct sockaddr *)&addr, sizeof addr)) != 0) {
    close(fd);
    return NULL;
  }
  struct swat3_voip *v = calloc(1, sizeof *v);
  if (!v) {
    close(fd);
    return NULL;
  }
  v->fd = fd;
  v->slot = slot_id;
  v->is_host = is_host;
  if (v->is_host) {
#ifdef _WIN32
    v->next_epoch = (uint32_t)(now_ms() ^ ((uint64_t)_getpid() << 16));
#else
    v->next_epoch = (uint32_t)(now_ms() ^ ((uint64_t)getpid() << 16));
#endif
    if (!v->next_epoch) v->next_epoch = 1;
  }
  if (!v->is_host) {
    v->peer_addr = addr;
  }
  return v;
}

void swat3_voip_close(struct swat3_voip *v)
{
  if (v) {
    close(v->fd);
    free(v);
  }
}

void swat3_voip_set_token(struct swat3_voip *v, uint32_t token)
{
  if (!v || v->is_host)
    return;
  v->token = token;
  if (token)
    register_client(v);
}

void swat3_voip_allow_slot(struct swat3_voip *v, uint8_t slot_id, uint32_t ipv4_addr, uint32_t token)
{
  if (!v || !v->is_host || slot_id == 0 || slot_id >= SWAT3_NET_MAX_PLAYERS)
    return;
  if (!ipv4_addr || !token) {
    ipv4_addr = 0;
    token = 0;
  }
  if (!ipv4_addr || v->allowed_ip[slot_id] != ipv4_addr || v->allowed_token[slot_id] != token) {
    memset(&v->peers[slot_id], 0, sizeof v->peers[slot_id]);
    v->seq_seen[slot_id] = 0;
    v->last_seq[slot_id] = 0;
    v->last_stream_id[slot_id] = 0;
    v->last_seen_ms[slot_id] = 0;
    v->peer_epoch[slot_id] = ipv4_addr && token ? new_epoch(v) : 0;
  }
  v->allowed_ip[slot_id] = ipv4_addr;
  v->allowed_token[slot_id] = token;
}

static int send_to_peers(const struct swat3_voip *v, const uint8_t *packet, size_t length)
{
  uint64_t now = now_ms();
  int result = 0;
  for (size_t i = 0; i < SWAT3_NET_MAX_PLAYERS; i++) {
    if (i == packet[4] || v->peers[i].expires_ms <= now)
      continue;
    const struct sockaddr_in *addr = &v->peers[i].addr;
    if (sendto(v->fd, packet, length, 0, (const struct sockaddr *)addr,
               sizeof *addr) != (ssize_t)length)
      result = -1;
  }
  return result;
}

int swat3_voip_send_pcm(struct swat3_voip *v, const int16_t *pcm, size_t nsamples)
{
  if (!v || (!pcm && nsamples) || (!v->is_host && !v->token))
    return -1;
  while (nsamples) {
    uint8_t packet[HEADER_SIZE + SWAT3_VOIP_FRAME_SAMPLES];
    size_t count = nsamples < SWAT3_VOIP_FRAME_SAMPLES ? nsamples : SWAT3_VOIP_FRAME_SAMPLES;
    size_t length = HEADER_SIZE + count;
    write_header(v, packet, 0);
    for (size_t i = 0; i < count; i++)
      packet[HEADER_SIZE + i] = swat3_voip_mulaw_encode(pcm[i]);
    if (v->is_host ? send_to_peers(v, packet, length) != 0
                   : send(v->fd, packet, length, 0) != (ssize_t)length)
      return -1;
    pcm += count;
    nsamples -= count;
  }
  return 0;
}

size_t swat3_voip_recv_pcm(struct swat3_voip *v, int16_t *out_pcm,
                          size_t max_samples, uint8_t *out_slot)
{
  if (!v || !out_pcm || !max_samples)
    return 0;
  if (!v->is_host && v->token && now_ms() >= v->next_register_ms)
    register_client(v);

  for (int i = 0; i < POLL_LIMIT; i++) {
    /* One extra byte lets us detect oversized datagrams even on truncation. */
    uint8_t packet[HEADER_SIZE + SWAT3_VOIP_FRAME_SAMPLES + 1u];
    struct sockaddr_in from = {0};
    socklen_t from_len = sizeof from;
    ssize_t length = recvfrom(v->fd, packet, sizeof packet, 0,
                              (struct sockaddr *)&from, &from_len);
    if (length < 0)
      return 0;
    if (from.sin_family != AF_INET ||
        length < HEADER_SIZE || (size_t)length >= sizeof packet ||
        memcmp(packet, "SVP1", 4) != 0)
      continue;
    uint8_t slot = packet[4];
    int registration = packet[5] == FLAG_REGISTER;
    if (slot >= SWAT3_NET_MAX_PLAYERS || slot == v->slot ||
        (registration ? (!v->is_host || length != HEADER_SIZE)
                      : (packet[5] != 0 || length == HEADER_SIZE)))
      continue;
    uint32_t stream_id = ((uint32_t)packet[8] << 24) | ((uint32_t)packet[9] << 16) |
                         ((uint32_t)packet[10] << 8) | (uint32_t)packet[11];
    uint64_t now = now_ms();
    if (v->is_host) {
      uint32_t token = ((uint32_t)packet[8] << 24) | ((uint32_t)packet[9] << 16) |
                       ((uint32_t)packet[10] << 8) | (uint32_t)packet[11];
      if (slot == 0 || !v->allowed_ip[slot] || !v->allowed_token[slot] ||
          !token || (token ^ v->allowed_token[slot]) != 0 || !from.sin_port ||
          from.sin_addr.s_addr != v->allowed_ip[slot])
        continue;
      if (v->peers[slot].expires_ms && now >= v->peers[slot].expires_ms) {
        memset(&v->peers[slot], 0, sizeof v->peers[slot]);
        v->seq_seen[slot] = 0;
        v->last_seq[slot] = 0;
        v->last_seen_ms[slot] = 0;
        v->peer_epoch[slot] = new_epoch(v);
      }
      if (registration && (from.sin_port != v->peers[slot].addr.sin_port ||
                           from.sin_addr.s_addr != v->peers[slot].addr.sin_addr.s_addr)) {
        v->seq_seen[slot] = 0;
        v->last_seq[slot] = 0;
        v->last_seen_ms[slot] = 0;
        v->peer_epoch[slot] = new_epoch(v);
      }
      v->peers[slot].addr = from;
      v->peers[slot].expires_ms = now + PEER_TIMEOUT_MS;
      if (registration)
        continue;
    } else if (from.sin_addr.s_addr != v->peer_addr.sin_addr.s_addr ||
               from.sin_port != v->peer_addr.sin_port) {
      continue;
    }

    uint16_t seq = ((uint16_t)packet[6] << 8) | packet[7];
    if (v->seq_seen[slot] && (v->is_host || stream_id == v->last_stream_id[slot]) &&
        now - v->last_seen_ms[slot] < PEER_TIMEOUT_MS &&
        (int16_t)(uint16_t)(seq - v->last_seq[slot]) <= 0)
      continue;
    v->seq_seen[slot] = 1;
    v->last_seq[slot] = seq;
    v->last_stream_id[slot] = stream_id;
    v->last_seen_ms[slot] = now;
    if (v->is_host) {
      if (!v->peer_epoch[slot]) v->peer_epoch[slot] = new_epoch(v);
      write_id(packet, v->peer_epoch[slot]); /* Never relay the sender's token. */
      (void)send_to_peers(v, packet, (size_t)length);
    }

    size_t count = (size_t)length - HEADER_SIZE;
    if (count > max_samples)
      count = max_samples;
    for (size_t j = 0; j < count; j++)
      out_pcm[j] = swat3_voip_mulaw_decode(packet[HEADER_SIZE + j]);
    if (out_slot)
      *out_slot = slot;
    return count;
  }
  return 0;
}
