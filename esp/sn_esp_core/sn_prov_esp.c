/* SafeNet provisioning on the ESP32. See sn_prov_esp.h. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_mesh.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "nvs.h"
#include "sdkconfig.h"

#include "sn_esp.h"
#include "sn_prov_esp.h"
#include "sn_prov/sn_prov_proto.h"

static const char *TAG = "prov";

#define NVS_NS "snprov"

/* Provisioned mesh ID: this prefix + company ID (big endian). The unprovisioned
 * one stays { 5a fe 4e 70 00 CONFIG_SN_MESH_ID_LAST } (main.c). */
static const uint8_t MESH_ID_PREFIX[4] = { 0x5a, 0xfe, 0x51, 0x7e };

static uint8_t role = SN_ROLE_UNSET;
static uint16_t company;

void sn_prov_esp_load(void)
{
	nvs_handle_t h;
	uint8_t r = SN_ROLE_UNSET;
	uint16_t c = 0;

	if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
		nvs_get_u8(h, "role", &r);
		nvs_get_u16(h, "company", &c);
		nvs_close(h);
	}
	if ((r == SN_ROLE_ROOT || r == SN_ROLE_ANCHOR) &&
	    c >= SN_PROV_COMPANY_MIN && c <= SN_PROV_COMPANY_MAX) {
		role = r;
		company = c;
		ESP_LOGI(TAG, "provisioned: company 0x%04x, role %s", company, sn_prov_role_name(role));
	} else {
		role = SN_ROLE_UNSET;
		company = 0;
		ESP_LOGW(TAG, "not provisioned: build's mesh ID (CONFIG_SN_MESH_ID_LAST)");
	}
}

bool sn_prov_esp_provisioned(void)
{
	return role != SN_ROLE_UNSET;
}

int sn_prov_esp_role(void)
{
	return role;
}

uint16_t sn_prov_esp_company(void)
{
	return company;
}

void sn_prov_esp_mesh_id(uint8_t id[6])
{
	if (!company) {
		const uint8_t legacy[6] = { 0x5a, 0xfe, 0x4e, 0x70, 0x00, CONFIG_SN_MESH_ID_LAST };

		memcpy(id, legacy, 6);
		return;
	}
	memcpy(id, MESH_ID_PREFIX, 4);
	id[4] = company >> 8;
	id[5] = company & 0xff;
}

static esp_err_t save(uint8_t r, uint16_t c)
{
	nvs_handle_t h;
	esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);

	if (err != ESP_OK) {
		return err;
	}
	err = nvs_set_u8(h, "role", r);
	if (err == ESP_OK) {
		err = nvs_set_u16(h, "company", c);
	}
	if (err == ESP_OK) {
		err = nvs_commit(h);
	}
	nvs_close(h);
	return err;
}

static void reboot_soon(void)
{
	fflush(stdout);
	vTaskDelay(pdMS_TO_TICKS(300));
	esp_restart();
}

static void to_stdout(const char *line)
{
	printf("%s\n", line);
	fflush(stdout);
}

static void reply(sn_prov_out_fn out, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void reply(sn_prov_out_fn out, const char *fmt, ...)
{
	char line[SN_PROV_LINE_MAX + 1];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	out(line);
}

static void reply_identity(sn_prov_out_fn out)
{
	uint8_t mac[6];
	/* Mesh layer: 1 = the root; 0 = an anchor that hasn't joined (wrong
	 * company for this site's root, or no root in range). */
	int layer = sn_is_root ? 1 : (sn_parent_ok ? esp_mesh_get_layer() : 0);

	esp_read_mac(mac, ESP_MAC_WIFI_STA);
	/* Reports the role this board runs now (provisioned or by the MAC rule). */
	reply(out, "SN-PROV v=%d kind=esp32 role=%s company=0x%04x id=0 key=0 prov=%d fw=%s "
	      "board=esp32 uid=%02x%02x%02x%02x%02x%02x mesh=%d",
	      SN_PROV_VERSION, sn_is_root ? "root" : "anchor", company, sn_prov_esp_provisioned(),
	      SN_FW_VERSION, MAC2STR(mac), layer < 0 ? 0 : layer);
}

bool sn_prov_esp_line_to(const char *line, sn_prov_out_fn out)
{
	struct sn_prov_cmd c;
	const char *why;
	esp_err_t err;

	sn_prov_parse(line, &c);
	switch (c.kind) {
	case SN_CMD_NONE:
		return false;
	case SN_CMD_QUERY:
		reply_identity(out);
		return true;
	case SN_CMD_BAD:
		reply(out, "SN-ERR %s", c.err);
		return true;
	case SN_CMD_BOOT:
		reply(out, "SN-ERR the ESP32 is flashed with esptool, no BOOT");
		return true;
	case SN_CMD_ESP:
		reply(out, "SN-ERR this is the ESP32: send SN? or SN SET ... here");
		return true;
	case SN_CMD_SET:
		why = sn_prov_check_set(&c, SN_ROLE_ROOT); /* the ESP32 rules */
		if (why) {
			reply(out, "SN-ERR %s", why);
			return true;
		}
		if ((c.role == SN_ROLE_ROOT) != sn_image_is_root) {
			/* The role is the image's: a root needs the root image. */
			reply(out, "SN-ERR this ESP32 runs the %s image, flash the %s image",
			      sn_image_is_root ? "root" : "anchor", sn_prov_role_name(c.role));
			return true;
		}
		err = save((uint8_t)c.role, (uint16_t)c.company);
		if (err != ESP_OK) {
			reply(out, "SN-ERR nvs %s", esp_err_to_name(err));
			return true;
		}
		reply(out, "SN-OK set company=0x%04lx role=%s, rebooting", (unsigned long)c.company,
		      sn_prov_role_name(c.role));
		reboot_soon();
		return true;
	case SN_CMD_ERASE: {
		nvs_handle_t h;

		if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
			nvs_erase_all(h);
			nvs_commit(h);
			nvs_close(h);
		}
		reply(out, "SN-OK erased, rebooting");
		reboot_soon();
		return true;
	}
	}
	return false;
}

bool sn_prov_esp_line(const char *line)
{
	return sn_prov_esp_line_to(line, to_stdout);
}

void sn_prov_esp_from_nrf(uint16_t c)
{
	static bool done;

	if (done || c < SN_PROV_COMPANY_MIN || c > SN_PROV_COMPANY_MAX) {
		return;
	}
	if (role == SN_ROLE_ANCHOR && company == c) {
		return;
	}
	done = true;
	if (save(SN_ROLE_ANCHOR, c) != ESP_OK) {
		ESP_LOGE(TAG, "could not store the nRF's company ID");
		return;
	}
	ESP_LOGW(TAG, "nRF is provisioned for company 0x%04x: adopting it, rebooting", c);
	reboot_soon();
}

#if CONFIG_ESP_CONSOLE_UART_NUM == 0 && !CONFIG_ESP_CONSOLE_NONE
static void console_task(void *arg)
{
	char line[96];
	size_t n = 0;

	(void)arg;
	while (1) {
		uint8_t ch;

		if (uart_read_bytes(UART_NUM_0, &ch, 1, portMAX_DELAY) != 1) {
			continue;
		}
		if (ch == '\r' || ch == '\n') {
			line[n] = '\0';
			if (n) {
				sn_prov_esp_line(line);
			}
			n = 0;
		} else if (n < sizeof(line) - 1) {
			line[n++] = (char)ch;
		}
	}
}

void sn_prov_esp_console_start(void)
{
	/* Anchors only: on the root the Pi link (or sn_calls_root) owns UART0 RX. */
	if (uart_driver_install(UART_NUM_0, 256, 0, 0, NULL, 0) != ESP_OK) {
		ESP_LOGW(TAG, "console input off: UART0 driver install failed");
		return;
	}
	xTaskCreate(console_task, "prov_console", 3072, NULL, 3, NULL);
}
#else
void sn_prov_esp_console_start(void)
{
}
#endif
