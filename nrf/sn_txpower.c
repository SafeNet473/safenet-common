/* See sn_txpower.h. Follows Zephyr's hci_pwr_ctrl sample. */
#include <errno.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/hci_vs.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>

#include "sn_txpower.h"

static const int8_t levels[] = {-40, -20, -16, -12, -8, -4, 0, 2, 3, 4, 5, 6, 7, 8};

int8_t sn_txp_step(int8_t dbm, int dir)
{
	if (dir > 0) {
		for (size_t i = 0; i < ARRAY_SIZE(levels); i++) {
			if (levels[i] > dbm) {
				return levels[i];
			}
		}
		return levels[ARRAY_SIZE(levels) - 1];
	}
	for (int i = ARRAY_SIZE(levels) - 1; i >= 0; i--) {
		if (levels[i] < dbm) {
			return levels[i];
		}
	}
	return levels[0];
}

static int set(uint8_t type, uint16_t handle, int8_t dbm, int8_t *selected)
{
	struct bt_hci_cp_vs_write_tx_power_level *cp;
	struct bt_hci_rp_vs_write_tx_power_level *rp;
	struct net_buf *buf = bt_hci_cmd_alloc(K_MSEC(100)), *rsp = NULL;
	int err;

	if (!buf) {
		return -ENOBUFS;
	}
	cp = net_buf_add(buf, sizeof(*cp));
	cp->handle_type = type;
	cp->handle = sys_cpu_to_le16(handle);
	cp->tx_power_level = dbm;
	err = bt_hci_cmd_send_sync(BT_HCI_OP_VS_WRITE_TX_POWER_LEVEL, buf, &rsp);
	if (err) {
		return err;
	}
	rp = (void *)rsp->data;
	if (rp->status) {
		err = -EIO;
	} else if (selected) {
		*selected = rp->selected_tx_power;
	}
	net_buf_unref(rsp);
	return err;
}

int sn_txp_adv(int8_t dbm, int8_t *selected)
{
	return set(BT_HCI_VS_LL_HANDLE_TYPE_ADV, 0, dbm, selected);
}

int sn_txp_conn(struct bt_conn *conn, int8_t dbm, int8_t *selected)
{
	uint16_t h;

	if (!conn || bt_hci_get_conn_handle(conn, &h)) {
		return -ENOTCONN;
	}
	return set(BT_HCI_VS_LL_HANDLE_TYPE_CONN, h, dbm, selected);
}

int sn_txp_iso_quality(struct bt_iso_chan *chan, struct sn_iso_quality *q)
{
	struct bt_hci_cp_le_read_iso_link_quality *cp;
	struct bt_hci_rp_le_read_iso_link_quality *rp;
	struct net_buf *buf, *rsp = NULL;
	uint16_t h;
	int err;

	if (!chan || !chan->iso || bt_hci_get_conn_handle(chan->iso, &h)) {
		return -ENOTCONN;
	}
	buf = bt_hci_cmd_alloc(K_MSEC(100));
	if (!buf) {
		return -ENOBUFS;
	}
	cp = net_buf_add(buf, sizeof(*cp));
	cp->handle = sys_cpu_to_le16(h);
	err = bt_hci_cmd_send_sync(BT_HCI_OP_LE_READ_ISO_LINK_QUALITY, buf, &rsp);
	if (err) {
		return err;
	}
	rp = (void *)rsp->data;
	err = rp->status ? -EIO : 0;
	if (!err) {
		q->tx_unacked = sys_le32_to_cpu(rp->tx_unacked_packets);
		q->tx_flushed = sys_le32_to_cpu(rp->tx_flushed_packets);
		q->tx_last_sub = sys_le32_to_cpu(rp->tx_last_subevent_packets);
		q->retransmitted = sys_le32_to_cpu(rp->retransmitted_packets);
		q->crc_error = sys_le32_to_cpu(rp->crc_error_packets);
		q->rx_unreceived = sys_le32_to_cpu(rp->rx_unreceived_packets);
		q->duplicate = sys_le32_to_cpu(rp->duplicate_packets);
	}
	net_buf_unref(rsp);
	return err;
}

int sn_txp_rssi(struct bt_conn *conn, int8_t *rssi)
{
	struct bt_hci_cp_read_rssi *cp;
	struct bt_hci_rp_read_rssi *rp;
	struct net_buf *buf, *rsp = NULL;
	uint16_t h;
	int err;

	if (!conn || bt_hci_get_conn_handle(conn, &h)) {
		return -ENOTCONN;
	}
	buf = bt_hci_cmd_alloc(K_MSEC(100));
	if (!buf) {
		return -ENOBUFS;
	}
	cp = net_buf_add(buf, sizeof(*cp));
	cp->handle = sys_cpu_to_le16(h);
	err = bt_hci_cmd_send_sync(BT_HCI_OP_READ_RSSI, buf, &rsp);
	if (err) {
		return err;
	}
	rp = (void *)rsp->data;
	*rssi = rp->rssi;
	err = rp->status ? -EIO : 0;
	net_buf_unref(rsp);
	return err;
}
