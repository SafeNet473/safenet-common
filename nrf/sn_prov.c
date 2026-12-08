/* SafeNet provisioning on the nRF: see sn_prov.h and sn_prov/sn_prov_proto.h. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#if defined(CONFIG_RETENTION_BOOT_MODE)
#include <zephyr/retention/bootmode.h>
#endif

#include "safenet_proto.h"
#include "sn_prov.h"
#include "sn_prov/sn_prov_proto.h"

LOG_MODULE_REGISTER(sn_prov, LOG_LEVEL_INF);

#if defined(CONFIG_SN_ANCHOR_ID)
#define MY_ROLE    SN_ROLE_ANCHOR
#define DEFAULT_ID CONFIG_SN_ANCHOR_ID
#elif defined(CONFIG_SN_WEARABLE_ID)
#define MY_ROLE    SN_ROLE_WEARABLE
#define DEFAULT_ID CONFIG_SN_WEARABLE_ID
#else
#error "sn_prov needs CONFIG_SN_ANCHOR_ID or CONFIG_SN_WEARABLE_ID"
#endif

static uint16_t company; /* 0 = not provisioned */
static uint8_t dev_id;
static uint8_t key[SN_PROV_KEY_LEN];
static bool has_key;
static volatile bool loaded;
static K_MUTEX_DEFINE(load_lock);

static int set_cb(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg)
{
	if (strcmp(name, "company") == 0 && len == sizeof(company)) {
		return read_cb(cb_arg, &company, sizeof(company)) < 0 ? -EIO : 0;
	}
	if (strcmp(name, "id") == 0 && len == sizeof(dev_id)) {
		return read_cb(cb_arg, &dev_id, sizeof(dev_id)) < 0 ? -EIO : 0;
	}
	if (strcmp(name, "key") == 0 && len == sizeof(key)) {
		has_key = read_cb(cb_arg, key, sizeof(key)) == sizeof(key);
		return has_key ? 0 : -EIO;
	}
	return -ENOENT;
}
SETTINGS_STATIC_HANDLER_DEFINE(sn_prov, "snprov", NULL, set_cb, NULL, NULL);

static bool id_valid(uint8_t id)
{
	return MY_ROLE == SN_ROLE_ANCHOR ? (id >= SN_ID_ANCHOR_MIN && id <= SN_ID_ANCHOR_MAX)
					 : (id >= SN_ID_WEAR_MIN && id <= SN_ID_WEAR_MAX);
}

void sn_prov_load(void)
{
	k_mutex_lock(&load_lock, K_FOREVER);
	if (!loaded) {
		int err = settings_subsys_init();

		if (!err) {
			/* The app's settings_load() may already have run our handler;
			 * loading the subtree again is harmless. */
			err = settings_load_subtree("snprov");
		}
		if (err) {
			LOG_ERR("settings: %d, using build defaults", err);
		}
		if (company < SN_PROV_COMPANY_MIN || company > SN_PROV_COMPANY_MAX ||
		    !id_valid(dev_id)) {
			company = 0;
			dev_id = 0;
			has_key = false;
		}
		loaded = true;
		if (company) {
			LOG_INF("provisioned: company 0x%04x, %s %u%s", company,
				sn_prov_role_name(MY_ROLE), dev_id,
				MY_ROLE == SN_ROLE_WEARABLE ? (has_key ? ", voice key set"
								       : ", NO voice key") : "");
		} else {
			LOG_WRN("not provisioned: build defaults (company 0x%04x, %s %d)",
				SN_COMPANY_ID, sn_prov_role_name(MY_ROLE), DEFAULT_ID);
		}
	}
	k_mutex_unlock(&load_lock);
}

/* Getters run in hot paths (every advertisement): load once, then read. */
#define ENSURE_LOADED() do { if (!loaded) { sn_prov_load(); } } while (0)

bool sn_prov_is_provisioned(void)
{
	ENSURE_LOADED();
	return company != 0;
}

uint16_t sn_prov_company(void)
{
	ENSURE_LOADED();
	return company ? company : SN_COMPANY_ID;
}

uint8_t sn_prov_device_id(void)
{
	ENSURE_LOADED();
	return company ? dev_id : DEFAULT_ID;
}

bool sn_prov_voice_key(uint8_t out[16])
{
	ENSURE_LOADED();
	if (!company || !has_key) {
		return false;
	}
	memcpy(out, key, sizeof(key));
	return true;
}

static void reply_identity(void)
{
	uint8_t uid[8] = {0};
	char hex[2 * sizeof(uid) + 1] = "0";
	ssize_t n = hwinfo_get_device_id(uid, sizeof(uid));

	for (ssize_t i = 0; i < n && i < (ssize_t)sizeof(uid); i++) {
		snprintf(&hex[2 * i], 3, "%02x", uid[i]);
	}
	printk("SN-PROV v=%d kind=nrf role=%s company=0x%04x id=%u key=%d prov=%d fw=%s "
	       "board=%s uid=%s\n",
	       SN_PROV_VERSION, sn_prov_role_name(MY_ROLE), sn_prov_company(),
	       sn_prov_device_id(), has_key && company, sn_prov_is_provisioned(), SN_FW_VERSION,
	       CONFIG_BOARD, hex);
}

/* With CONFIG_LOG_PRINTK in deferred mode, printk goes through the log thread,
 * which may sleep for up to CONFIG_LOG_PROCESS_THREAD_SLEEP_MS (1 s) before
 * sending it: wake it so replies leave at once. */
static void reply_now(void)
{
#if defined(CONFIG_LOG_PRINTK) && defined(CONFIG_LOG_MODE_DEFERRED)
	log_thread_trigger();
#endif
}

/* ---- the anchor's ESP32 ("SN ESP ...") ------------------------------------ */
static int (*esp_send)(const char *line, size_t n);
static K_SEM_DEFINE(esp_answer, 0, 1);

void sn_prov_set_esp_link(int (*send)(const char *line, size_t n))
{
	esp_send = send;
}

void sn_prov_from_esp(const char *line, size_t n)
{
	char out[SN_PROV_LINE_MAX + 1];
	size_t k = 0;

	/* One line, printable ASCII only: it goes straight to the host. */
	for (size_t i = 0; i < n && k < SN_PROV_LINE_MAX; i++) {
		char ch = line[i];

		if (ch == '\r' || ch == '\n') {
			continue;
		}
		out[k++] = (ch >= 0x20 && ch < 0x7f) ? ch : '?';
	}
	out[k] = '\0';
	if (k) {
		printk("%s\n", out);
		reply_now();
	}
	k_sem_give(&esp_answer);
}

/* Sends line to the ESP32; with wait, true once it answered. */
static bool to_esp(const char *line, bool wait)
{
	if (!esp_send) {
		return false;
	}
	k_sem_reset(&esp_answer);
	if (esp_send(line, strlen(line)) != 0) {
		return false;
	}
	return !wait || k_sem_take(&esp_answer, K_MSEC(SN_PROV_ESP_TIMEOUT_MS)) == 0;
}

static void reboot_soon(void)
{
	/* Wait until the reply has been handed to the console, or it is lost in
	 * the reboot (the totem then never saw SN-OK, 2026-12-02). */
	reply_now();
	for (int i = 0; i < 200 && log_data_pending(); i++) {
		k_msleep(10);
	}
	k_msleep(300); /* let the reply leave the USB console */
	sys_reboot(SYS_REBOOT_COLD);
}

static void handle_line(const char *line)
{
	struct sn_prov_cmd c;
	const char *why;
	int err;

	sn_prov_parse(line, &c);
	switch (c.kind) {
	case SN_CMD_NONE:
		return;
	case SN_CMD_QUERY:
		reply_identity();
		reply_now();
		return;
	case SN_CMD_BAD:
		printk("SN-ERR %s\n", c.err);
		reply_now();
		return;
	case SN_CMD_SET: {
		why = sn_prov_check_set(&c, MY_ROLE);
		if (why) {
			printk("SN-ERR %s\n", why);
			reply_now();
			return;
		}
		uint16_t co = (uint16_t)c.company;
		uint8_t id = (uint8_t)c.id;

		/* id and key first: company is the "provisioned" flag, written last. */
		err = settings_save_one("snprov/id", &id, sizeof(id));
		if (!err && c.has_key) {
			err = settings_save_one("snprov/key", c.key, sizeof(c.key));
		}
		if (!err) {
			err = settings_save_one("snprov/company", &co, sizeof(co));
		}
		memset(&c, 0, sizeof(c)); /* don't leave the key on the stack */
		if (err) {
			printk("SN-ERR flash write %d\n", err);
			reply_now();
			return;
		}
		printk("SN-OK set company=0x%04x id=%u, rebooting\n", co, id);
		reboot_soon();
		return;
	}
	case SN_CMD_ESP:
		if (!esp_send) {
			printk("SN-ERR no ESP32 on this board\n");
		} else if (!to_esp(c.fwd, true)) {
			printk("SN-ERR esp32 did not answer (firmware from before SN ESP, "
			       "or the link is down)\n");
		}
		reply_now();
		return;
	case SN_CMD_ERASE:
		/* The whole anchor goes back to factory: its ESP32 too. Its answer
		 * isn't waited for (an old ESP32 never sends one). */
		to_esp("SN ERASE", false);
		settings_delete("snprov/company");
		settings_delete("snprov/id");
		settings_delete("snprov/key");
		printk("SN-OK erased, rebooting\n");
		reboot_soon();
		return;
	case SN_CMD_BOOT:
#if defined(CONFIG_BUILD_OUTPUT_UF2)
		/* Adafruit UF2 bootloader (Pro Micro / nice!nano / Argon): GPREGRET
		 * 0x57 means stay in the bootloader's drive mode. */
		printk("SN-OK bootloader\n");
		reply_now();
		k_msleep(300);
		NRF_POWER->GPREGRET = 0x57;
		sys_reboot(SYS_REBOOT_WARM);
#elif defined(CONFIG_RETENTION_BOOT_MODE)
		/* MCUboot with USB serial recovery (PCB wearable): the boot mode in
		 * GPREGRET keeps MCUboot in recovery after the reboot, where the
		 * host uploads an image with mcumgr (safenet-wearable
		 * tools/usb_update.py). */
		if (bootmode_set(BOOT_MODE_TYPE_BOOTLOADER) != 0) {
			printk("SN-ERR boot mode not set\n");
			reply_now();
			return;
		}
		printk("SN-OK bootloader\n");
		reply_now();
		k_msleep(300);
		sys_reboot(SYS_REBOOT_WARM);
#else
		printk("SN-ERR no USB bootloader on this board: program it over SWD\n");
		reply_now();
#endif
		return;
	}
}

bool sn_prov_console_char(int ch)
{
	static char line[96];
	static size_t n;
	static bool active;

	if (!active) {
		if (ch != 'S') {
			return false;
		}
		active = true;
		n = 0;
	}
	if (ch == '\r' || ch == '\n') {
		line[n] = '\0';
		active = false;
		handle_line(line);
		memset(line, 0, sizeof(line));
		return true;
	}
	if (ch == 0x1b) { /* Esc: abandon the line */
		active = false;
		return true;
	}
	if (n < sizeof(line) - 1) {
		line[n++] = (char)ch;
	}
	return true;
}
