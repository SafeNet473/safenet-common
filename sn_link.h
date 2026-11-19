#pragma once
/* SafeNet UART framing (anchor nRF <-> anchor ESP).
 *
 * frame = COBS(body || crc16_le(body)) || 0x00
 *
 * COBS removes every 0x00 from the encoded bytes, so 0x00 only ever marks the
 * end of a frame: after a lost or corrupted byte the receiver resyncs at the
 * next 0x00 (Test 1's 0xA5 sync byte could appear inside payloads and cost
 * up to ~1 s of frames). The CRC rejects whatever got damaged. */
#include <stddef.h>
#include <stdint.h>

/* sn_hdr_t (7) + the largest payload sn_hdr_t.len allows (255): a root
 * downlink body, e.g. VOICE_DATA, crosses the UART unchanged. */
#define SN_LINK_MAX_BODY (7 + 255)
/* Worst-case encoded size for a body of n bytes, CRC and delimiter included. */
#define SN_LINK_FRAME_MAX(n) ((n) + 2 + ((n) + 2) / 254 + 2)

/* CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF. */
static inline uint16_t sn_crc16(const uint8_t *p, size_t n)
{
	uint16_t crc = 0xFFFF;

	while (n--) {
		crc ^= (uint16_t)*p++ << 8;
		for (int b = 0; b < 8; b++) {
			crc = (crc & 0x8000) ? (uint16_t)(crc << 1) ^ 0x1021 : (uint16_t)(crc << 1);
		}
	}
	return crc;
}

/* Returns encoded length (no delimiter). out needs n + n/254 + 1 bytes. */
static inline size_t sn_cobs_encode(const uint8_t *in, size_t n, uint8_t *out)
{
	size_t code_i = 0, o = 1;
	uint8_t code = 1;

	for (size_t i = 0; i < n; i++) {
		if (in[i] == 0) {
			out[code_i] = code;
			code_i = o++;
			code = 1;
		} else {
			out[o++] = in[i];
			if (++code == 0xFF) {
				out[code_i] = code;
				code_i = o++;
				code = 1;
			}
		}
	}
	out[code_i] = code;
	return o;
}

/* in excludes the 0x00 delimiter. Returns decoded length, 0 if malformed or if
 * the decoded data would not fit in out_max bytes (out is never written past
 * out_max). Decoded data can be longer than n: a run of 0x01 bytes decodes to
 * one zero each, so n bytes can give n - 1 bytes. */
static inline size_t sn_cobs_decode(const uint8_t *in, size_t n, uint8_t *out, size_t out_max)
{
	size_t i = 0, o = 0;

	while (i < n) {
		uint8_t code = in[i++];

		if (code == 0) {
			return 0;
		}
		for (uint8_t k = 1; k < code; k++) {
			if (i >= n || in[i] == 0 || o >= out_max) {
				return 0;
			}
			out[o++] = in[i++];
		}
		if (code != 0xFF && i < n) {
			if (o >= out_max) {
				return 0;
			}
			out[o++] = 0;
		}
	}
	return o;
}

/* body -> complete frame in out (size SN_LINK_FRAME_MAX(n)). Returns bytes to send. */
static inline size_t sn_link_pack(const void *body, size_t n, uint8_t *out)
{
	uint8_t tmp[SN_LINK_MAX_BODY + 2];
	uint16_t crc;

	if (n > SN_LINK_MAX_BODY) {
		return 0;
	}
	for (size_t i = 0; i < n; i++) {
		tmp[i] = ((const uint8_t *)body)[i];
	}
	crc = sn_crc16(tmp, n);
	tmp[n] = crc & 0xFF;
	tmp[n + 1] = crc >> 8;

	size_t len = sn_cobs_encode(tmp, n + 2, out);

	out[len++] = 0x00;
	return len;
}

/* One received frame (delimiter stripped) -> body in out (SN_LINK_MAX_BODY + 2
 * bytes). Returns body length, 0 if malformed or the CRC fails. */
static inline size_t sn_link_unpack(const uint8_t *in, size_t n, uint8_t *out)
{
	if (n > SN_LINK_FRAME_MAX(SN_LINK_MAX_BODY)) {
		return 0;
	}

	size_t len = sn_cobs_decode(in, n, out, SN_LINK_MAX_BODY + 2);

	if (len < 3) {
		return 0;
	}
	len -= 2;
	if (sn_crc16(out, len) != (uint16_t)(out[len] | out[len + 1] << 8)) {
		return 0;
	}
	return len;
}
