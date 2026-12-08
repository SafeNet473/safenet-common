/* SafeNet provisioning: one firmware image per board type, identity set at setup.
 *
 * Every board of a type (anchor nRF, wearable, ESP32) runs the same image. At
 * setup the totem (Raspberry Pi, tools/provision/safenet_provision.py) writes
 * the board's identity into its flash over the USB console:
 *
 *   company  the customer's ID, 0x0001-0xFFFE. It is SN_COMPANY_ID at run time:
 *            the manufacturer ID in the wearable's 8-byte sn_adv_t, the value
 *            anchors filter on, and (ESP32) part of the mesh ID. So one
 *            customer's boards never hear or join another's.
 *   id       anchor nRF 1-63, wearable 64-254 (ESP32s have none)
 *   key      wearable only: its AES-128 voice key (32 hex digits). Write-only:
 *            SN? says whether one is set, never what it is. The totem keeps a
 *            copy for the Pi's call bridge.
 *   role     ESP32 only: root or anchor
 *
 * Stored in Zephyr settings (nRF) or NVS (ESP32): it survives reflashing over
 * UF2, esptool or JLinkExe loadfile. Unprovisioned boards behave exactly as
 * before (CONFIG_SN_COMPANY_ID, CONFIG_SN_*_ID, CONFIG_CIS_DEV_KEY,
 * CONFIG_SN_ROOT_MAC).
 *
 * Line protocol on the console, ASCII, one line each (\n or \r\n). On the nRF
 * consoles a line must start with 'S' (no single-key command uses it), so
 * typing a command never fires the single-key test commands.
 *
 *   host -> device
 *     SN?                                        report identity
 *     SN SET company=<c> id=<n> [key=<32 hex>]   nRF
 *     SN SET company=<c> role=<root|anchor>      ESP32
 *     SN ERASE                                   forget it all (back to build defaults)
 *     SN BOOT                                    reboot into the USB bootloader: the
 *                                                UF2 drive, or MCUboot serial recovery
 *     SN ESP?  /  SN ESP <command>               anchor nRF: run "SN?" / "SN <command>"
 *                                                on its own ESP32 (next paragraph)
 *
 *   An Argon's ESP32 has no USB: its nRF passes "SN ESP ..." lines to it over
 *   their UART (SN_T_PROV frames, safenet_proto.h) and prints the ESP32's one
 *   reply line on its own console unchanged, so the host reads an
 *   "SN-PROV ... kind=esp32 ..." line on the nRF's port. No reply within
 *   SN_PROV_ESP_TIMEOUT_MS: "SN-ERR esp32 did not answer ...", which is what
 *   ESP32 firmware from before 2026-12-02 gives. SN ERASE on an anchor nRF
 *   also erases its ESP32. SN SET doesn't need to: the ESP32 takes the
 *   company from the nRF's status frames (sn_nrf_status_t.company).
 *
 *   device -> host (replies start with "SN-"; log lines may interleave)
 *     SN-PROV v=2 kind=<nrf|esp32> role=<anchor|wearable|root> company=0x<hex> id=<n>
 *             key=<0|1> prov=<0|1> fw=<version> board=<CONFIG_BOARD|esp32> uid=<hex>
 *             [mesh=<layer>]   ESP32 only: its mesh layer, 1 = the root, 0 = not joined
 *     SN-OK <what>        (SET and ERASE reboot the board about 300 ms later)
 *     SN-ERR <reason>
 *
 * This file and sn_prov_parse.c are plain C (no OS), shared by Zephyr,
 * ESP-IDF and the host test (test_sn_prov_parse.c).
 */
#ifndef SN_PROV_PROTO_H
#define SN_PROV_PROTO_H

#include <stdbool.h>
#include <stdint.h>

#define SN_PROV_VERSION 2
#define SN_FW_VERSION   "2.0.0"

#define SN_PROV_COMPANY_MIN 0x0001
#define SN_PROV_COMPANY_MAX 0xFFFE /* 0xFFFF is the unprovisioned SafeNet default */
#define SN_PROV_KEY_LEN     16
#define SN_PROV_LINE_MAX    160  /* an SN_T_PROV line, either way */
#define SN_PROV_FWD_MAX     64   /* a command forwarded to the ESP32, NUL included */
#define SN_PROV_ESP_TIMEOUT_MS 2000

enum sn_prov_role {
	SN_ROLE_UNSET = 0,
	SN_ROLE_ROOT = 1,
	SN_ROLE_ANCHOR = 2,
	SN_ROLE_WEARABLE = 3,
};

enum sn_prov_cmd_kind {
	SN_CMD_NONE = 0, /* not for us (empty, or not starting with "SN") */
	SN_CMD_QUERY,
	SN_CMD_SET,
	SN_CMD_ERASE,
	SN_CMD_BOOT,
	SN_CMD_ESP, /* "SN ESP ...": fwd holds the command for the ESP32 */
	SN_CMD_BAD, /* starts with "SN" but malformed: reply SN-ERR <err> */
};

struct sn_prov_cmd {
	enum sn_prov_cmd_kind kind;
	long company; /* -1 when absent */
	long id;      /* -1 when absent */
	int role;     /* enum sn_prov_role, SN_ROLE_UNSET when absent */
	bool has_key;
	uint8_t key[SN_PROV_KEY_LEN];
	const char *err;
	char fwd[SN_PROV_FWD_MAX]; /* SN_CMD_ESP: "SN?", "SN SET ...", "SN ERASE" */
};

void sn_prov_parse(const char *line, struct sn_prov_cmd *out);

/* Checks a parsed SET against this board. board_role is the image's fixed
 * role for an nRF (ANCHOR or WEARABLE), or SN_ROLE_ROOT for an ESP32 (which
 * takes role=root|anchor and no id). NULL when valid, else a reason. */
const char *sn_prov_check_set(const struct sn_prov_cmd *c, int board_role);

const char *sn_prov_role_name(int role);

#endif
