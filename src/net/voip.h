/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_VOIP_H
#define SWAT3_VOIP_H

#include <stddef.h>
#include <stdint.h>

#define SWAT3_VOIP_RATE 8000u
#define SWAT3_VOIP_FRAME_SAMPLES 160u

struct swat3_voip;

uint8_t swat3_voip_mulaw_encode(int16_t pcm);
int16_t swat3_voip_mulaw_decode(uint8_t code);

/* The host binds udp_port. Clients use an ephemeral port and an IPv4 peer_ip. */
struct swat3_voip *swat3_voip_open(uint16_t udp_port, uint8_t slot_id,
                                  const char *peer_ip, int is_host);
void swat3_voip_close(struct swat3_voip *v);
/* Authorizes a host-side slot by IPv4 address in network byte order. Zero clears it. */
void swat3_voip_set_token(struct swat3_voip *v, uint32_t token);
void swat3_voip_allow_slot(struct swat3_voip *v, uint8_t slot_id, uint32_t ipv4_addr, uint32_t token);
/* Splits PCM across frames. Returns 0 on success or -1 on a send failure. */
int swat3_voip_send_pcm(struct swat3_voip *v, const int16_t *pcm, size_t nsamples);
/* Polls without blocking. Returns the samples copied from one voice frame,
 * or zero when none is available. out_slot may be NULL. */
size_t swat3_voip_recv_pcm(struct swat3_voip *v, int16_t *out_pcm,
                          size_t max_samples, uint8_t *out_slot);

#endif
