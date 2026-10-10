#pragma once
/* SafeNet message format shared by wearable, anchor nRF, anchor ESP and root.
 * Plain C so Zephyr and ESP-IDF can both include it. All targets are
 * little-endian; multi-byte fields are little-endian on the wire. */
#include <stdint.h>

#define SN_PROTO_VER 1

/* IDs: 0 root, 1-63 anchors, 64-254 wearables, 255 broadcast. */
#define SN_ID_ROOT       0x00
#define SN_ID_ANCHOR_MIN 1
#define SN_ID_ANCHOR_MAX 63
#define SN_ID_WEAR_MIN   64
#define SN_ID_WEAR_MAX   254
#define SN_ID_BCAST      0xFF

enum sn_type {
	SN_T_ATTACH = 1, /* anchor -> root: wearable X is connected to me */
	SN_T_DETACH = 2, /* anchor -> root: wearable X disconnected */
	SN_T_ALERT  = 3, /* wearable -> root, relayed by its anchor */
	SN_T_CMD    = 4, /* root -> wearable, through its last anchor */
	SN_T_HELLO  = 5, /* anchor ESP -> root every 3 s: sn_hello_t health, not de-duplicated */
};

typedef struct __attribute__((packed)) {
	uint8_t  ver;     /* SN_PROTO_VER: how to treat the frame */
	uint8_t  src_id;  /* who created it (not who relayed it) */
	uint8_t  dest_id; /* final destination: SN_ID_ROOT uplink, wearable downlink */
	uint8_t  type;    /* enum sn_type: how to parse the payload */
	uint16_t seq;     /* per src_id; dedup key = (src_id, seq), e.g. wearable 3's alert #57 */
	uint8_t  len;     /* payload bytes that follow */
} sn_hdr_t;

/* SN_T_ATTACH / SN_T_DETACH payload. src_id is the anchor. */
typedef struct __attribute__((packed)) {
	uint8_t  wearable_id;
	uint16_t conn_cnt; /* from the wearable's advertisement: highest wins at the root */
	int8_t   rssi;     /* of the advertisement the anchor connected from */
} sn_attach_t;

/* SN_T_HELLO payload. src_id is the anchor ID learned from its nRF
 * (SN_ID_BCAST until the nRF has sent a frame); the root keys on the MAC. */
typedef struct __attribute__((packed)) {
	uint8_t  layer;       /* mesh layer: 2 = straight to the root */
	int8_t   parent_rssi; /* this anchor's link to its mesh parent */
	uint8_t  queued;      /* frames waiting to reach the root */
	uint8_t  rsv;
	uint32_t uptime_s;
	uint16_t uart_ok;     /* frames from the nRF (wraps) */
	uint16_t uart_bad;
} sn_hello_t;

/* Wearable advertising: manufacturer-specific data (AD type 0xFF) body.
 * Anchors connect only to advertisers carrying SN_COMPANY_ID and an ID in
 * the wearable range. 0xFFFF is the Bluetooth SIG test/unassigned ID. */
#define SN_COMPANY_ID 0xFFFF

typedef struct __attribute__((packed)) {
	uint16_t company;  /* SN_COMPANY_ID */
	uint8_t  wearable_id;
	uint16_t conn_cnt; /* value the next connection gets; persisted across reboots */
} sn_adv_t;

#ifdef __cplusplus
#define SN_STATIC_ASSERT static_assert
#else
#define SN_STATIC_ASSERT _Static_assert
#endif
SN_STATIC_ASSERT(sizeof(sn_hdr_t) == 7, "sn_hdr_t must be 7 bytes");
SN_STATIC_ASSERT(sizeof(sn_attach_t) == 4, "sn_attach_t must be 4 bytes");
SN_STATIC_ASSERT(sizeof(sn_adv_t) == 5, "sn_adv_t must be 5 bytes");
SN_STATIC_ASSERT(sizeof(sn_hello_t) == 12, "sn_hello_t must be 12 bytes");

/* Wraparound-safe: is seq a newer than b? */
static inline int sn_seq_newer(uint16_t a, uint16_t b)
{
	return (int16_t)(a - b) > 0;
}
