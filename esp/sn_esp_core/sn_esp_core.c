/*
 * SafeNet ESP: one image for every ESP32.
 *
 * Role and mesh ID come from provisioning (sn_prov_esp.c). Unprovisioned,
 * the board whose STA MAC equals CONFIG_SN_ROOT_MAC is the fixed mesh root
 * and sits on the PC's USB (root.c). Every other board is an anchor: it reads
 * SafeNet frames from its nRF over UART2 and forwards them to the root
 * (anchor.c). The mesh setup is mesh_bench's (Test 2): fixed root, no router,
 * fixed channel, here with a separate mesh ID so old bench boards stay out.
 *
 * LED (GPIO2): root   — solid with >= 1 anchor connected, slow blink without.
 *              anchor — solid when joined, fast blink while searching;
 *                       a short off-flicker per frame forwarded.
 */
#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include "sn_prov_esp.h"
#include "sn_prov/sn_prov_proto.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_wifi.h"
#include "esp_mac.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_mesh.h"
#include "esp_mesh_internal.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "nvs_flash.h"

#include "sn_esp.h"

static const char *TAG = "safenet";

#define LED_GPIO  GPIO_NUM_2
#define LED_TICK_MS 25

bool sn_is_root;
volatile bool sn_parent_ok;
volatile int64_t sn_parent_up_us;
volatile int sn_child_count;
static volatile int flicker_ticks;

void sn_led_flicker(void)
{
	flicker_ticks = 3; /* 75 ms off */
}

static void led_task(void *arg)
{
	gpio_reset_pin(LED_GPIO);
	gpio_set_direction(LED_GPIO, GPIO_MODE_OUTPUT);
	for (uint32_t tick = 0;; tick++) {
		bool linked = sn_is_root ? sn_child_count > 0 : sn_parent_ok;
		int level;

		if (flicker_ticks > 0) {
			flicker_ticks--;
			level = 0;
		} else if (linked) {
			level = 1;
		} else {
			/* root: 1 s period; anchor: 250 ms period */
			level = sn_is_root ? (tick / 20) & 1 : (tick / 5) & 1;
		}
		gpio_set_level(LED_GPIO, level);
		vTaskDelay(pdMS_TO_TICKS(LED_TICK_MS));
	}
}

static bool parse_mac(const char *s, uint8_t mac[6])
{
	return sscanf(s, "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx",
		      &mac[0], &mac[1], &mac[2], &mac[3], &mac[4], &mac[5]) == 6;
}

static const char *bw_name(wifi_interface_t ifx)
{
	wifi_bandwidth_t bw;

	if (esp_wifi_get_bandwidth(ifx, &bw) != ESP_OK) {
		return "?";
	}
	return bw == WIFI_BW20 ? "20" : bw == WIFI_BW40 ? "40" : "other";
}

/* Both mesh interfaces at 20 MHz (see SN_MESH_HT20), set before Wi-Fi starts.
 * The IDF refuses a bandwidth for a disabled interface, so AP+STA mode (what
 * the mesh runs in) is set first. Setting it after esp_mesh_start() instead
 * returned ESP_OK, but no anchor, old or new, could join that root
 * (2026-11-10): changing a running mesh AP breaks it. */
static void wifi_ht20_before_start(void)
{
#if CONFIG_SN_MESH_HT20
	ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
	esp_err_t ap = esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW20);
	esp_err_t sta = esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW20);

	ESP_LOGI(TAG, "wifi bandwidth before start: AP %s, STA %s", esp_err_to_name(ap),
		 esp_err_to_name(sta));
#endif
}

static void mesh_log_bw(void)
{
#if CONFIG_SN_MESH_HT20
	const char *note = "";
#else
	const char *note = " (IDF default)";
#endif
	ESP_LOGI(TAG, "mesh bandwidth: AP %s MHz, STA %s MHz%s", bw_name(WIFI_IF_AP),
		 bw_name(WIFI_IF_STA), note);
}

/* Parent selection and switching (see SN_MESH_SWITCH_PARENT). The library is
 * closed and its defaults undocumented, so they are logged next to ours. */
static void mesh_parent_tune(void)
{
	mesh_rssi_threshold_t th;
	mesh_switch_parent_t p;

	if (esp_mesh_get_rssi_threshold(&th) == ESP_OK) {
		ESP_LOGI(TAG, "mesh rssi thresholds: high %d medium %d low %d", th.high, th.medium,
			 th.low);
	}
	if (esp_mesh_get_switch_parent_paras(&p) != ESP_OK) {
		ESP_LOGW(TAG, "mesh parent switch: can't read the defaults");
		return;
	}
	ESP_LOGI(TAG, "mesh parent switch default: duration %d ms, cnx %d, select %d, switch %d, "
		 "backoff %d", p.duration_ms, p.cnx_rssi, p.select_rssi, p.switch_rssi,
		 p.backoff_rssi);
#if CONFIG_SN_MESH_SWITCH_PARENT
	/* The header asks for select > switch, but the library's own defaults
	 * are equal (-78/-78) and accepted, so equal is allowed here. */
	_Static_assert(CONFIG_SN_MESH_SELECT_RSSI >= CONFIG_SN_MESH_SWITCH_RSSI,
		       "select RSSI must not be below switch RSSI");
	p.duration_ms = CONFIG_SN_MESH_WEAK_MS;
	p.cnx_rssi = CONFIG_SN_MESH_CNX_RSSI;
	p.select_rssi = CONFIG_SN_MESH_SELECT_RSSI;
	p.switch_rssi = CONFIG_SN_MESH_SWITCH_RSSI;

	esp_err_t err = esp_mesh_set_switch_parent_paras(&p);

	if (err == ESP_OK && esp_mesh_get_switch_parent_paras(&p) == ESP_OK) {
		ESP_LOGI(TAG, "mesh parent switch set: duration %d ms, cnx %d, select %d, switch %d, "
			 "backoff %d", p.duration_ms, p.cnx_rssi, p.select_rssi, p.switch_rssi,
			 p.backoff_rssi);
	} else {
		ESP_LOGW(TAG, "mesh parent switch: set failed (%s), defaults kept",
			 esp_err_to_name(err));
	}
#endif
}

static void mesh_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
	switch (id) {
	case MESH_EVENT_STARTED:
		ESP_LOGI(TAG, "<STARTED>");
		if (sn_is_root) {
			/* Root stays root and stops hunting for the (absent) router. */
			ESP_ERROR_CHECK(esp_mesh_set_self_organized(false, false));
		}
		break;
	case MESH_EVENT_PARENT_CONNECTED: {
		mesh_event_connected_t *c = data;

		sn_parent_up_us = esp_timer_get_time();
		sn_parent_ok = true;
		ESP_LOGI(TAG, "<PARENT_CONNECTED> layer %d, parent " MACSTR,
			 c->self_layer, MAC2STR(c->connected.bssid));
		break;
	}
	case MESH_EVENT_PARENT_DISCONNECTED: {
		mesh_event_disconnected_t *d = data;

		sn_parent_ok = false;
		if (!sn_is_root) {
			ESP_LOGW(TAG, "<PARENT_DISCONNECTED> reason %d", d->reason);
		}
		break;
	}
	case MESH_EVENT_CHILD_CONNECTED: {
		mesh_event_child_connected_t *c = data;

		sn_child_count++;
		ESP_LOGI(TAG, "<CHILD_CONNECTED> " MACSTR " (AP %s MHz)", MAC2STR(c->mac),
			 bw_name(WIFI_IF_AP));
		break;
	}
	case MESH_EVENT_CHILD_DISCONNECTED: {
		mesh_event_child_disconnected_t *c = data;

		if (sn_child_count > 0) {
			sn_child_count--;
		}
		ESP_LOGW(TAG, "<CHILD_DISCONNECTED> " MACSTR, MAC2STR(c->mac));
		break;
	}
	case MESH_EVENT_ROUTING_TABLE_ADD:
	case MESH_EVENT_ROUTING_TABLE_REMOVE: {
		mesh_event_routing_table_change_t *r = data;

		ESP_LOGI(TAG, "<ROUTING_TABLE_%s> %d, total %d",
			 id == MESH_EVENT_ROUTING_TABLE_ADD ? "ADD" : "REMOVE",
			 r->rt_size_change, r->rt_size_new);
		break;
	}
	case MESH_EVENT_NO_PARENT_FOUND: {
		mesh_event_no_parent_found_t *n = data;

		ESP_LOGW(TAG, "<NO_PARENT_FOUND> scans %d", n->scan_times);
		break;
	}
	default:
		break;
	}
}

void app_main(void)
{
	uint8_t me[6], root[6], mesh_id[6];
	esp_err_t err = nvs_flash_init();

	if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
		ESP_ERROR_CHECK(nvs_flash_erase());
		err = nvs_flash_init();
	}
	ESP_ERROR_CHECK(err);

	/* Role and mesh: as provisioned by the totem (sn_prov_esp.c), else the
	 * bench rules (CONFIG_SN_ROOT_MAC, CONFIG_SN_MESH_ID_LAST). */
	sn_prov_esp_load();
	ESP_ERROR_CHECK(esp_read_mac(me, ESP_MAC_WIFI_STA));
	if (sn_prov_esp_provisioned()) {
		sn_is_root = sn_prov_esp_role() == SN_ROLE_ROOT;
	} else {
		if (!parse_mac(CONFIG_SN_ROOT_MAC, root)) {
			ESP_LOGE(TAG, "bad CONFIG_SN_ROOT_MAC \"%s\"", CONFIG_SN_ROOT_MAC);
			abort();
		}
		sn_is_root = memcmp(me, root, 6) == 0;
	}
	sn_prov_esp_mesh_id(mesh_id);
	/* "-> role ROOT" is what the dashboard counts root reboots by: keep it. */
	ESP_LOGI(TAG, "STA MAC " MACSTR " -> role %s, channel %d, company 0x%04x%s",
		 MAC2STR(me), sn_is_root ? "ROOT" : "ANCHOR", CONFIG_SN_MESH_CHANNEL,
		 sn_prov_esp_company(), sn_prov_esp_provisioned() ? "" : " (not provisioned)");
	ESP_ERROR_CHECK(esp_netif_init());
	ESP_ERROR_CHECK(esp_event_loop_create_default());

	wifi_init_config_t wcfg = WIFI_INIT_CONFIG_DEFAULT();

	ESP_ERROR_CHECK(esp_wifi_init(&wcfg));
	/* RAM storage: no stale mesh/Wi-Fi state carried between runs. */
	ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
	wifi_ht20_before_start();
	ESP_ERROR_CHECK(esp_wifi_start());

	ESP_ERROR_CHECK(esp_mesh_init());
	ESP_ERROR_CHECK(esp_event_handler_register(MESH_EVENT, ESP_EVENT_ANY_ID,
						   &mesh_event_handler, NULL));
	ESP_ERROR_CHECK(esp_mesh_set_topology(MESH_TOPO_TREE));
	ESP_ERROR_CHECK(esp_mesh_set_max_layer(CONFIG_SN_MESH_MAX_LAYER));
	ESP_ERROR_CHECK(esp_mesh_disable_ps());
	/* esp_mesh.h: with an encrypted mesh AP use ~30 s. At 10 s idle anchors
	 * were disassociated every 10 s and their frames silently lost. */
	ESP_ERROR_CHECK(esp_mesh_set_ap_assoc_expire(30));

	/* All boards must agree on fixed root; only one is designated. */
	ESP_ERROR_CHECK(esp_mesh_fix_root(true));
	if (sn_is_root) {
		ESP_ERROR_CHECK(esp_mesh_set_type(MESH_ROOT));
	}

	mesh_cfg_t cfg = MESH_INIT_CONFIG_DEFAULT();

	memcpy(cfg.mesh_id.addr, mesh_id, 6);
	cfg.channel = CONFIG_SN_MESH_CHANNEL;
	cfg.allow_channel_switch = false;
	/* No router exists; the SSID is a placeholder the root never joins. */
	cfg.router.ssid_len = strlen("safenet-none");
	memcpy(cfg.router.ssid, "safenet-none", cfg.router.ssid_len);
	cfg.router.allow_router_switch = false;
	/* Open for now. With WPA2, IDF 6 turns on PMF; several anchors on one root
	 * then never finished the 4-way handshake (root: reason 15 every 10 s, data
	 * dropped; anchor: "Association refused temporarily"). TODO: encryption. */
	ESP_ERROR_CHECK(esp_mesh_set_ap_authmode(WIFI_AUTH_OPEN));
	cfg.mesh_ap.max_connection = CONFIG_SN_MESH_AP_CONNECTIONS;
	cfg.mesh_ap.nonmesh_max_connection = 0;
	ESP_ERROR_CHECK(esp_mesh_set_config(&cfg));
	mesh_parent_tune();
	ESP_ERROR_CHECK(esp_mesh_start());
	mesh_log_bw();

	xTaskCreate(led_task, "led", 2048, NULL, 2, NULL);
	if (sn_is_root) {
		root_start();
	} else {
		anchor_start();
	}
}
