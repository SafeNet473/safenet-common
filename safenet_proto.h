#pragma once
/* SafeNet message format shared by wearable, anchor nRF, anchor ESP and root.
 * Plain C so Zephyr and ESP-IDF can both include it. All targets are
 * little-endian; multi-byte fields are little-endian on the wire. */
#include <stddef.h>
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
	SN_T_CMD    = 4, /* root -> every anchor nRF -> wearable: sn_cmd_remind_t (reminders) */
	SN_T_HELLO  = 5, /* anchor ESP -> root every 3 s: sn_hello_t health, not de-duplicated */
	SN_T_SIGHTING   = 6, /* anchor nRF -> root every SN_SIGHT_WINDOW_MS, one per wearable heard */
	SN_T_NRF_STATUS = 7, /* anchor nRF -> its ESP only, at boot and every SN_NRF_STATUS_MS */
	/* Voice call: root <-> anchor ESP <-> anchor nRF <-> CIS <-> wearable.
	 * Only the root opens a link, in answer to a fall or SOS alert. Root
	 * messages carry dest_id = wearable; the root picks the anchor and
	 * addresses that anchor ESP's MAC on the mesh. */
	SN_T_VOICE_OPEN  = 8,  /* root -> anchor nRF: sn_voice_open_t */
	SN_T_VOICE_DATA  = 9,  /* root -> anchor nRF: sn_voice_data_t + frames, not de-duplicated */
	SN_T_VOICE_CLOSE = 10, /* root -> anchor nRF: sn_voice_close_t */
	SN_T_VOICE_STATE = 11, /* anchor nRF -> root on every change and every SN_VOICE_STATE_MS: sn_voice_state_t */
	SN_T_VOICE_UP    = 12, /* anchor nRF -> root: sn_voice_data_t + frames, not de-duplicated */
	SN_T_CALL_EVENT  = 13, /* root -> Pi only: sn_call_event_t */
	/* anchor nRF <-> its own ESP only, never on the mesh: one provisioning
	 * console line (sn_prov/sn_prov_proto.h, "SN ESP ..."), ASCII without
	 * newline or NUL, at most SN_PROV_LINE_MAX bytes. ESPs from before
	 * 2026-12-02 forward unknown types to the root, which only logs them
	 * ("MSG type=14"). */
	SN_T_PROV        = 14,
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

/* SN_T_ALERT payload. src_id/seq are the relaying anchor's (so the anchor
 * ESP keeps learning its own ID); the alert itself is (wearable_id,
 * event_seq), which the root/dashboard de-duplicate on, since every anchor
 * that hears the wearable relays it. */
enum sn_event_kind {
	SN_EVT_NONE = 0,
	SN_EVT_FALL = 1, /* fall detector decision */
	SN_EVT_SOS  = 2, /* red button: call now */
	SN_EVT_CANCEL = 3, /* green button: cancels this wearable's newest FALL or SOS */
	/* Green pressed while a reminder was repeating: the wearer confirmed the
	 * newest one it played (the seq in sn_adv_t.remind_ack). Not an alarm:
	 * the root only reports it (ALERT kind=REMIND_OK), and the Pi marks the
	 * reminder confirmed. Added 2026-12-05. */
	SN_EVT_REMIND_OK = 4,
};

/* How long the wearer can cancel, on the wearable from the fall's confirmation
 * or the red press, and on the root from the first ALERT. The fall detector's
 * ~2 s check comes first, so a fall goes live about 22 s after its candidate.
 * The root starts later, so a cancel in the last moment still reaches it; a
 * lost cancel costs an unwanted call, never a missed one. The wearable plays a
 * reminder halfway through a fall's grace and "calling for help" at its end
 * (sn_alarm.c). The Android relay app uses the same two values. */
#define SN_GRACE_FALL_MS 20000
#define SN_GRACE_SOS_MS  5000

typedef struct __attribute__((packed)) {
	uint8_t  wearable_id;
	uint8_t  kind;      /* enum sn_event_kind */
	uint16_t event_seq; /* from the advertisement */
	int8_t   rssi;      /* of that advertisement at this anchor */
} sn_alert_t;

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
	/* Added 2026-11-10: the parent's softAP BSSID (all zero if unknown). The
	 * root also accepts the older 12-byte HELLO without it. */
	uint8_t  parent[6];
} sn_hello_t;

#define SN_HELLO_V1_SIZE 12 /* sn_hello_t before parent[] */

/* SN_T_SIGHTING payload. src_id is the anchor. One window's summary of a
 * wearable's advertisements; anchors send nothing for wearables not heard. */
#define SN_SIGHT_WINDOW_MS 1000

typedef struct __attribute__((packed)) {
	uint8_t  wearable_id;
	int8_t   rssi_avg;  /* mean over the window, dBm */
	int8_t   rssi_max;  /* strongest in the window, dBm */
	uint8_t  n_heard;   /* advertisements heard in the window (saturates at 255) */
	uint16_t event_seq; /* latest seen; a change means a new alert (e.g. a fall) */
	uint8_t  flags;     /* SN_WEAR_F_* of the latest advertisement. Anchors from
			     * before 2026-11-05 send the 6 bytes above only. */
	/* Battery (sn_batt_t, below) from the latest advertisement that carried
	 * one; batt_pct = SN_BATT_PCT_UNKNOWN when none did. Anchors from before
	 * 2026-11-12 send the 7 bytes above only. */
	uint8_t  batt_pct;
	uint8_t  batt_state;
	uint8_t  batt_vbat20;
	/* Added 2026-12-05: sn_adv_t.remind_ack of the latest advertisement (0 =
	 * none). Anchors from before send the 10 bytes above only. */
	uint8_t  remind_ack;
} sn_sighting_t;
#define SN_SIGHTING_LEN_V1 6 /* up to event_seq */
#define SN_SIGHTING_LEN_V2 7 /* + flags */
#define SN_SIGHTING_LEN_V3 10 /* + battery */

/* SN_T_NRF_STATUS payload. src_id is the anchor ID, which is how the ESP
 * learns it even when no wearable is around. The ESP keeps the last one and
 * does not forward it; an uptime that goes backwards means the nRF rebooted. */
#define SN_NRF_STATUS_MS 5000

typedef struct __attribute__((packed)) {
	uint32_t uptime_s;
	uint16_t adv_heard;    /* SafeNet advertisements accepted (wraps) */
	uint16_t link_dropped; /* frames dropped because the UART queue was full (wraps) */
	/* Added 2026-11-17: the nRF's provisioned company ID, 0 = not provisioned
	 * (sn_prov/sn_prov_proto.h). The ESP adopts it, so provisioning an anchor's
	 * nRF also sets its ESP (the Argon's ESP32 has no USB of its own). ESPs
	 * from before ignore the longer frame; new ESPs accept the 8-byte one. */
	uint16_t company;
} sn_nrf_status_t;
#define SN_NRF_STATUS_LEN_V1 8 /* before company */

/* ---- Voice call ----------------------------------------------------------
 * LC3 and AES-128-CCM exist only at the ends (Pi and wearable). Anchors and the
 * root's mesh side move opaque frames between the Pi and a bidirectional CIS,
 * one call per anchor. Moving a call is a VOICE_CLOSE to the old anchor and a
 * VOICE_OPEN to the new one; it happens only when a link fails or fails its
 * probe, never because the location changed.
 *
 * The link comes up during the grace period and carries probe frames over the
 * whole path, with the mic off, so the root measures the real path before the
 * call needs it. Going live changes only what the frames hold.
 *
 * Every frame starts with session (4) | counter (2), little-endian:
 *   session 0   probe: sn_voice_probe_t padded with zeros to frame_len. Never
 *               decrypted or played. The root does not pass these to the Pi.
 *   otherwise   audio: voice ciphertext | 4-byte tag. Sessions are random and
 *               never 0. */
#define SN_VOICE_CODEC_LC3 1

#define SN_VOICE_LC3_OCTETS      40 /* 32 kbit/s at 10 ms */
#define SN_VOICE_CRYPTO_OVERHEAD 10 /* session 4, counter 2, tag 4 */
#define SN_VOICE_FRAME_OCTETS    (SN_VOICE_LC3_OCTETS + SN_VOICE_CRYPTO_OVERHEAD)
#define SN_VOICE_SESSION_PROBE   0

typedef struct __attribute__((packed)) {
	uint32_t session;    /* SN_VOICE_SESSION_PROBE */
	uint16_t counter;    /* +1 per frame; a gap at the far end is a lost frame */
	uint16_t rx_ok;      /* wearable -> root: downlink frames received (wraps); else 0 */
	uint16_t rx_missing; /* wearable -> root: downlink frames lost (wraps); else 0 */
} sn_voice_probe_t;

/* sn_voice_open_t.dirs */
#define SN_VOICE_DIR_DOWN 0x01 /* root -> wearable speaker */
#define SN_VOICE_DIR_UP   0x02 /* wearable mic -> root */

typedef struct __attribute__((packed)) {
	uint8_t  stream_id;      /* chosen by the root, echoed in every voice message */
	uint8_t  codec;          /* SN_VOICE_CODEC_LC3, both directions */
	uint16_t sample_rate_hz; /* 16000 */
	uint16_t frame_us;       /* 10000 */
	uint8_t  octets;         /* bytes per frame on the CIS: SN_VOICE_FRAME_OCTETS */
	uint8_t  prebuffer;      /* down: frames to buffer before the first SDU (jitter) */
	uint8_t  dirs;           /* SN_VOICE_DIR_*: normally both */
	uint8_t  up_batch;       /* up: frames per mesh packet; the anchor ESP does the batching */
} sn_voice_open_t;

/* VOICE_DATA and VOICE_UP payload, followed by n_frames * frame_len bytes.
 * Several frames per packet: the mesh is capped by packets per second, not
 * bytes (Test 2). Down: frames whose slot has already passed at the anchor
 * are dropped, not played late. Up: the root's jitter buffer does the same. */
typedef struct __attribute__((packed)) {
	uint8_t  stream_id;
	uint8_t  n_frames;
	uint8_t  frame_len;   /* = octets from VOICE_OPEN */
	uint16_t first_frame; /* frame number of the first frame; +1 per frame_us,
			       * counted per direction from 0 at stream start */
} sn_voice_data_t;

#define SN_VOICE_MAX_FRAMES(frame_len) ((255 - sizeof(sn_voice_data_t)) / (frame_len))

typedef struct __attribute__((packed)) {
	uint8_t stream_id;
	uint8_t reason; /* enum sn_voice_reason */
} sn_voice_close_t;

enum sn_voice_state {
	SN_VOICE_IDLE       = 0,
	SN_VOICE_CONNECTING = 1, /* ACL + CIS setup to the wearable (it auto-answers) */
	SN_VOICE_STREAMING  = 2,
	SN_VOICE_CLOSED     = 3, /* reason says why */
	SN_VOICE_RECONNECTING = 4, /* link lost; the anchor retries for SN_VOICE_RETRY_MS */
};

enum sn_voice_reason {
	SN_VOICE_R_NONE        = 0,
	SN_VOICE_R_ROOT_CLOSED = 1, /* VOICE_CLOSE received */
	SN_VOICE_R_NOT_HEARD   = 2, /* wearable not in this anchor's scan cache */
	SN_VOICE_R_CONN_FAILED = 3, /* ACL or CIS setup failed */
	SN_VOICE_R_LINK_LOST   = 4, /* link lost and SN_VOICE_RETRY_MS of retries failed */
	SN_VOICE_R_STARVED     = 5, /* no VOICE_DATA for SN_VOICE_STARVE_MS */
	SN_VOICE_R_BUSY        = 6, /* another stream is open on this anchor */
	SN_VOICE_R_BAD_CONFIG  = 7,
	SN_VOICE_R_CANCELLED   = 8, /* VOICE_CLOSE: the wearer pressed green */
	SN_VOICE_R_MOVING      = 9, /* VOICE_CLOSE: the root is trying another anchor */
};

#define SN_VOICE_STARVE_MS 2000
#define SN_VOICE_STATE_MS  1000
#define SN_VOICE_RETRY_MS  3000
/* Either end: no valid SDU for this long means the link is lost; drop it and
 * start over without waiting for the supervision timeout. The anchor sends a
 * filler frame in any slot it has nothing for, so silence is never normal. */
#define SN_VOICE_SILENT_MS 300

/* HCI disconnect reasons the anchor sends, so a wearable can tell a finished
 * call from a move. A supervision timeout means the link was lost. */
#define SN_VOICE_DISC_ENDED  0x13 /* stop answering */
#define SN_VOICE_DISC_MOVING 0x14 /* stay connectable, another anchor is coming */

typedef struct __attribute__((packed)) {
	uint8_t  stream_id;
	uint8_t  wearable_id;
	uint8_t  state;       /* enum sn_voice_state */
	uint8_t  reason;      /* enum sn_voice_reason */
	uint16_t sent;        /* down: SDUs sent to the wearable (wraps) */
	uint16_t late;        /* down: frames dropped for arriving after their slot (wraps) */
	uint16_t underruns;   /* down: SDU slots with no frame ready (wraps) */
	uint16_t up_frames;   /* up: mic frames received from the wearable (wraps) */
	uint16_t up_missing;  /* up: CIS intervals with no valid SDU from the wearable (wraps) */
	uint8_t  attempts;    /* connection attempts since VOICE_OPEN (saturates) */
	uint8_t  reconnects;  /* links re-established since VOICE_OPEN (saturates) */
} sn_voice_state_t;

/* SN_T_CALL_EVENT payload, root -> Pi, on every phase change. */
enum sn_call_phase {
	SN_CALL_PH_GRACE     = 1, /* alert raised, wearer can cancel, no audio */
	SN_CALL_PH_LIVE      = 2, /* start audio for stream_id */
	SN_CALL_PH_REPAIRING = 3, /* link lost, audio paused, being restored */
	SN_CALL_PH_ENDED     = 4,
	SN_CALL_PH_CANCELLED = 5, /* the wearer pressed green */
	SN_CALL_PH_NO_CALL   = 6, /* alert stands, but no call: at the limit or no anchor */
	SN_CALL_PH_NO_VOICE  = 7, /* alert stands, but every anchor's link was too weak
				   * at the grace end: no voice opened. Final for the call. */
};

typedef struct __attribute__((packed)) {
	uint8_t stream_id;   /* 0 for SN_CALL_PH_NO_CALL */
	uint8_t wearable_id;
	uint8_t anchor_id;   /* 0 if none yet */
	uint8_t kind;        /* enum sn_event_kind that raised it */
	uint8_t phase;       /* enum sn_call_phase */
	uint8_t reason;      /* enum sn_voice_reason, for ENDED, NO_CALL and NO_VOICE */
} sn_call_event_t;

/* Wearable advertising: manufacturer-specific data (AD type 0xFF) body.
 * Anchors connect only to advertisers carrying SN_COMPANY_ID and an ID in
 * the wearable range. 0xFFFF is the Bluetooth SIG test/unassigned ID. */
#if defined(CONFIG_SN_COMPANY_ID)
/* Bench builds set another value, so other SafeNet systems nearby ignore them:
 * on 2026-11-05 test SOS presses reached another team's root and placed a real
 * phone call. Anchors and wearables of one system must agree. */
#define SN_COMPANY_ID CONFIG_SN_COMPANY_ID
#else
#define SN_COMPANY_ID 0xFFFF
#endif

typedef struct __attribute__((packed)) {
	uint16_t company;  /* SN_COMPANY_ID */
	uint8_t  wearable_id;
	/* Was uint16_t conn_cnt, which nothing read (the connect-based anchors
	 * are gone) and wearables left at 0. Since 2026-12-05: the seq of the
	 * last reminder this wearable played (sn_cmd_remind_t), 0 = none yet. */
	uint8_t  remind_ack;
	uint8_t  rsv;      /* 0 */
	uint16_t event_seq; /* bumped per fall/SOS, persisted; anchors alert on a change */
	uint8_t  event_kind; /* low nibble: enum sn_event_kind of the latest event_seq;
			      * top bits: SN_WEAR_F_* status of the wearable */
} sn_adv_t;

/* sn_adv_t.event_kind is split: the kind of the latest event in the low
 * nibble (0-4 today), wearable status in the top bits, so the advertisement
 * stays 8 bytes. Anchors pass the flags up in sn_sighting_t.flags. */
#define SN_EVT_KIND_MASK 0x0F
#define SN_WEAR_F_TOUCH  0x40 /* has a touch (worn) sensor: SN_WEAR_F_WORN is valid */
#define SN_WEAR_F_WORN   0x80 /* the touch sensor is touched: worn */
#define SN_WEAR_F_MASK   (SN_WEAR_F_TOUCH | SN_WEAR_F_WORN)

/* Wearable battery: a second AD structure in the same advertisement, Service
 * Data with the Bluetooth Battery Service UUID 0x180F, so its first byte is
 * the standard battery level. It is separate from sn_adv_t because anchors
 * from before 2026-11-12 accept only an 8-byte sn_adv_t and stop parsing at
 * it, so they never see this one. Wearables without a battery monitor (the
 * breadboard Pro Micro) leave it out. Anchors copy it into sn_sighting_t. */
#define SN_BATT_UUID16      0x180F
#define SN_BATT_PCT_UNKNOWN 0xFF

enum sn_batt_state {
	SN_BATT_ST_UNKNOWN     = 0, /* no charger status */
	SN_BATT_ST_DISCHARGING = 1, /* on battery, no USB */
	SN_BATT_ST_CHARGING    = 2,
	SN_BATT_ST_FULL        = 3, /* USB in, charge complete */
	SN_BATT_ST_FAULT       = 4, /* USB in, charger fault (TS, OVP, safety timer...) */
};

typedef struct __attribute__((packed)) {
	uint8_t pct;    /* 0-100 from the resting-voltage curve; reads high while charging */
	uint8_t state;  /* enum sn_batt_state */
	uint8_t vbat20; /* battery voltage in 20 mV steps (0-5.10 V); 0 = unknown */
} sn_batt_t;

typedef struct __attribute__((packed)) {
	uint16_t  uuid; /* SN_BATT_UUID16, little-endian */
	sn_batt_t batt;
} sn_batt_ad_t;

/* ---- Reminders: root -> wearable ------------------------------------------
 * A nurse (Pi dashboard -> root console "remind <wid> <id>") or the root's
 * call manager (NO_VOICE) asks a wearable to play a recorded clip.
 *
 *   root      picks seq (1-255, never 0 and never the wearable's current
 *             remind_ack), sends SN_T_CMD {wid, id, seq} reliably to EVERY
 *             anchor it knows (dest_id = wid), so a wrong location costs
 *             nothing. Acked when any SIGHTING of wid carries remind_ack ==
 *             seq; failed after SN_REMIND_TIMEOUT_MS.
 *   anchor    advertises sn_remind_adv_t (non-connectable, about every 20 ms)
 *             holding every pending reminder, one per wearable (a newer one for
 *             the same wearable replaces the older), until it hears that
 *             wearable's beacon with remind_ack == seq, or SN_REMIND_TIMEOUT_MS.
 *   wearable  duty-cycled passive scan; on a new seq for its own ID it plays
 *             the clip and advertises remind_ack = seq in sn_adv_t. */
#define SN_REMIND_MEDS     1 /* "time to take your medicine" */
#define SN_REMIND_PHONE    2 /* "please check your phone" */
#define SN_REMIND_STATION  3 /* "please come to the nurse station" */
#define SN_REMIND_WATER    4 /* "time to drink some water" (2026-12-05) */
#define SN_REMIND_NO_VOICE 16 /* during an alarm: help told, no call possible */

#define SN_REMIND_TIMEOUT_MS 60000
#define SN_REMIND_MAGIC      'R'
#define SN_REMIND_ADV_MAX    8 /* entries in one 31-byte legacy advertisement */

/* SN_T_CMD payload, and one entry of the anchor's advertisement. */
typedef struct __attribute__((packed)) {
	uint8_t wearable_id;
	uint8_t id;  /* SN_REMIND_* */
	uint8_t seq; /* 1-255; the wearable echoes it in sn_adv_t.remind_ack */
} sn_cmd_remind_t;

/* Anchor advertising: manufacturer data (AD type 0xFF), the first and only AD
 * structure of an ADV_NONCONN_IND, so wearables can check it at fixed offsets.
 * 3 + 3 * n bytes, n = 1..SN_REMIND_ADV_MAX. 'R' (82) is also a valid
 * wearable ID, so the length tells the two apart: a wearable's sn_adv_t is
 * exactly 8 bytes, and 3 + 3n never is. Anchors and wearables check it. */
typedef struct __attribute__((packed)) {
	uint16_t company; /* SN_COMPANY_ID (provisioned) */
	uint8_t  magic;   /* SN_REMIND_MAGIC */
	sn_cmd_remind_t e[]; /* n entries */
} sn_remind_adv_t;
#define SN_REMIND_ADV_LEN(n) (sizeof(sn_remind_adv_t) + (n) * sizeof(sn_cmd_remind_t))

#ifdef __cplusplus
#define SN_STATIC_ASSERT static_assert
#else
#define SN_STATIC_ASSERT _Static_assert
#endif
SN_STATIC_ASSERT(sizeof(sn_hdr_t) == 7, "sn_hdr_t must be 7 bytes");
SN_STATIC_ASSERT(sizeof(sn_attach_t) == 4, "sn_attach_t must be 4 bytes");
SN_STATIC_ASSERT(sizeof(sn_adv_t) == 8, "sn_adv_t must be 8 bytes");
SN_STATIC_ASSERT(sizeof(sn_alert_t) == 5, "sn_alert_t must be 5 bytes");
SN_STATIC_ASSERT(sizeof(sn_hello_t) == 18, "sn_hello_t must be 18 bytes");
SN_STATIC_ASSERT(offsetof(sn_hello_t, parent) == SN_HELLO_V1_SIZE, "parent[] follows the v1 fields");
SN_STATIC_ASSERT(sizeof(sn_sighting_t) == 11, "sn_sighting_t must be 11 bytes");
SN_STATIC_ASSERT(offsetof(sn_sighting_t, remind_ack) == SN_SIGHTING_LEN_V3, "remind_ack follows the v3 fields");
SN_STATIC_ASSERT(sizeof(sn_batt_ad_t) == 5, "sn_batt_ad_t must be 5 bytes");
SN_STATIC_ASSERT(sizeof(sn_nrf_status_t) == 10, "sn_nrf_status_t must be 10 bytes");
SN_STATIC_ASSERT(sizeof(sn_voice_open_t) == 10, "sn_voice_open_t must be 10 bytes");
SN_STATIC_ASSERT(sizeof(sn_voice_data_t) == 5, "sn_voice_data_t must be 5 bytes");
SN_STATIC_ASSERT(sizeof(sn_voice_close_t) == 2, "sn_voice_close_t must be 2 bytes");
SN_STATIC_ASSERT(sizeof(sn_voice_state_t) == 16, "sn_voice_state_t must be 16 bytes");
SN_STATIC_ASSERT(sizeof(sn_voice_probe_t) == 10, "sn_voice_probe_t must be 10 bytes");
SN_STATIC_ASSERT(sizeof(sn_call_event_t) == 6, "sn_call_event_t must be 6 bytes");
SN_STATIC_ASSERT(sizeof(sn_cmd_remind_t) == 3, "sn_cmd_remind_t must be 3 bytes");
SN_STATIC_ASSERT(SN_REMIND_ADV_LEN(SN_REMIND_ADV_MAX) <= 29, "reminder advert must fit a legacy PDU");

/* Wraparound-safe: is seq a newer than b? */
static inline int sn_seq_newer(uint16_t a, uint16_t b)
{
	return (int16_t)(a - b) > 0;
}
