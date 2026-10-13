#pragma once
/* ESP-WIFI-MESH for both roles: tree, fixed root (CONFIG_SN_ROOT_MAC), no
 * router, fixed channel. Bodies on the mesh are SafeNet bodies
 * (sn_hdr_t + payload) sent as MESH_PROTO_BIN.
 *
 * Anchor: talks upstream. sn_mesh_up_send() queues a body and holds it until
 * the mesh is ready (joined and SN_SETTLE_US past the join), so nothing is
 * lost while the mesh forms; a failed send is retried. The anchor's nRF rx
 * callback routes VOICE_UP to sn_mesh_up_send_now() instead, so audio never
 * waits behind the queue.
 * Root: receives. Every body from any anchor goes to the rx callback with the
 * relaying anchor ESP's MAC.
 * Downlink (root -> one anchor): sn_mesh_down_send(). The anchor's rx
 * callback hands bodies for a wearable to sn_nrf_link_send() unchanged.
 *
 * Replaces the globals in sn_esp.h once implemented. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* After a (re)join the root learns the node's route ~3 s later (M2a);
 * frames sent before that are stranded. */
#define SN_SETTLE_US (5 * 1000000LL)
#define SN_MESH_UP_DEPTH 16

/* Role from the STA MAC; brings up Wi-Fi and the mesh. Call once from app_main. */
void sn_mesh_start(void);
bool sn_mesh_is_root(void);

/* Anchor: joined and settled. Root: always true once started. */
bool sn_mesh_ready(void);

/* ---- Upstream (anchor -> root) ------------------------------------------ */

/* Queues a copy of body (n <= SN_LINK_MAX_BODY). Never blocks. Returns 0 or
 * -1 if the queue is full (counted as dropped). */
int sn_mesh_up_send(const void *body, size_t n);

/* One send attempt with MESH_TOS_DEF, no queue, no retry, never blocks: for
 * messages where a late one is worthless, HELLO (the next replaces it) and
 * VOICE_UP (late audio is lost audio, Test 2). Returns 0 or -1 if not ready
 * or esp_mesh_send() failed. */
int sn_mesh_up_send_now(const void *body, size_t n);

struct sn_mesh_link {
	bool     up;          /* parent connected */
	int      layer;       /* 1 = root, 2 = straight to the root */
	int8_t   parent_rssi; /* 0 if not up */
	uint8_t  queued;      /* bodies waiting in the upstream queue */
	uint32_t sent, retried, dropped;
};

void sn_mesh_link_info(struct sn_mesh_link *out);

/* ---- Downlink (root -> anchor) ------------------------------------------ */

/* Root only. Sends body to the anchor ESP with this STA MAC.
 * reliable = true: MESH_TOS_P2P, retried, may arrive late (commands such as
 * VOICE_OPEN/CLOSE). reliable = false: MESH_TOS_DEF, one attempt, never
 * blocks the caller (VOICE_DATA: late audio is lost audio anyway, Test 2).
 * Returns 0 or -1. */
int sn_mesh_down_send(const uint8_t to_mac[6], const void *body, size_t n, bool reliable);

/* ---- Receiving (root: uplink; anchor: downlink) ------------------------- */

/* from_mac is the STA MAC of the board that sent the body (the root, for an
 * anchor). Runs in the mesh rx task; keep it short. */
typedef void (*sn_mesh_rx_cb_t)(const uint8_t from_mac[6], const uint8_t *body, size_t n);

void sn_mesh_on_rx(sn_mesh_rx_cb_t cb);

/* Root: direct children currently associated. */
int sn_mesh_child_count(void);
