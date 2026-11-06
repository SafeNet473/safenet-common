#pragma once
/* Runtime TX power and link RSSI for the nRF52840 boards, through the Zephyr
 * vendor HCI command (CONFIG_BT_CTLR_TX_PWR_DYNAMIC_CONTROL). Advertising and
 * each ACL connection have their own power. The SoftDevice Controller has no
 * handle type for a CIS (adv, scan/init, conn, sync, ISO broadcaster only),
 * so a CIS is expected to follow its ACL's power: check with a power sweep.
 *
 * These send HCI commands and wait for the reply: never call them from a
 * Bluetooth callback (the BT RX thread), only from a thread or work item. */
#include <stdint.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/iso.h>

#define SN_TXP_NONE INT8_MIN /* "no override" */

/* The nRF52840's levels, lowest first. */
int8_t sn_txp_step(int8_t dbm, int dir); /* next level up (dir > 0) or down */

/* Each returns 0 and the level the controller chose in *selected (may be
 * NULL), or a negative errno. */
int sn_txp_adv(int8_t dbm, int8_t *selected);              /* legacy advertising set 0 */
int sn_txp_conn(struct bt_conn *conn, int8_t dbm, int8_t *selected);

/* The controller's per-CIS counters (HCI LE Read ISO Link Quality), since the
 * CIS was set up. */
struct sn_iso_quality {
	uint32_t tx_unacked;   /* sent, not acknowledged in the flush timeout */
	uint32_t tx_flushed;   /* never acknowledged: lost on the way to the peer */
	uint32_t tx_last_sub;  /* needed the last subevent */
	uint32_t retransmitted;
	uint32_t crc_error;
	uint32_t rx_unreceived; /* never arrived from the peer */
	uint32_t duplicate;
};

int sn_txp_iso_quality(struct bt_iso_chan *chan, struct sn_iso_quality *q);

/* RSSI of the peer's packets on this connection, dBm. */
int sn_txp_rssi(struct bt_conn *conn, int8_t *rssi);
