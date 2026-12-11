/*
 * Album art: AVRCP cover art, which is OBEX over an L2CAP channel in Enhanced
 * Retransmission Mode. bt.c owns the channel; this handles what goes over it.
 * Plain C, tested on PC.
 */
#ifndef COVER_H
#define COVER_H

#include <stdbool.h>
#include <stdint.h>

#define COVER_HANDLE_LEN 7
#define COVER_MPS        1000      /* largest piece of data we accept per frame */
#define COVER_SDU_MAX    2000      /* largest OBEX packet we accept */
#define COVER_IMAGE_MAX  (96 * 1024)

typedef struct {
	/* send one L2CAP payload on the cover art channel */
	void (*send)(void *ctx, const uint8_t *data, int len);
	void (*connected)(void *ctx);                      /* ready for requests */
	void (*image)(void *ctx, const uint8_t *jpeg, int len);
	void (*log)(void *ctx, const char *msg);
	void *ctx;
} cover_io_t;

/* The channel is configured. The channel ids are needed for the checksum. */
void cover_start(const cover_io_t *io, uint16_t local_cid, uint16_t remote_cid, uint32_t now_ms);
void cover_stop(void);
void cover_receive(const uint8_t *payload, int len, uint32_t now_ms);
/* Fetch the thumbnail for a handle of COVER_HANDLE_LEN digits. A request made
 * while another is running follows it. */
void cover_request(const char *handle, uint32_t now_ms);
void cover_poll(uint32_t now_ms);
bool cover_ready(void);

/* L2CAP frame check sequence (CRC-16) */
uint16_t cover_fcs(uint16_t crc, const uint8_t *p, int len);

#endif
