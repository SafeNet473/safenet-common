/* SafeNet provisioning on the ESP32: role (root/anchor) and company ID in NVS.
 * The role must match the image (sn_image_is_root): SET refuses the other one.
 * See sn_prov/sn_prov_proto.h.
 *
 * How a board gets them:
 *   root    the totem sends "SN SET company=<c> role=root" on its USB console
 *           (through the Pi link's line callback, sn_calls_root.c)
 *   anchor  from its own nRF: every SN_T_NRF_STATUS carries the nRF's
 *           provisioned company ID. The Argon's ESP32 has no USB: the host
 *           reaches it through the nRF ("SN ESP ...", SN_T_PROV frames); a
 *           DevKit anchor also takes console commands.
 *
 * Unprovisioned boards keep the build's mesh ID, ending in
 * CONFIG_SN_MESH_ID_LAST. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Call right after nvs_flash_init(). */
void sn_prov_esp_load(void);

bool sn_prov_esp_provisioned(void);
int sn_prov_esp_role(void);          /* enum sn_prov_role: ROOT, ANCHOR or UNSET */
uint16_t sn_prov_esp_company(void);  /* 0 when not provisioned */

/* Mesh ID: one per company, so two customers' meshes never join. */
void sn_prov_esp_mesh_id(uint8_t id[6]);

/* One console line. True if it was a provisioning command (handled); the
 * reply goes to stdout. */
bool sn_prov_esp_line(const char *line);

/* Same, with the reply line (no newline) handed to out instead: an Argon's
 * anchor sends it back to its nRF as an SN_T_PROV frame. out must have sent
 * it by the time it returns: SET and ERASE reboot about 300 ms later. */
typedef void (*sn_prov_out_fn)(const char *line);
bool sn_prov_esp_line_to(const char *line, sn_prov_out_fn out);

/* Anchor without a console reader of its own: reads UART0 lines. No-op when
 * the console is off (Argon, CONFIG_ESP_CONSOLE_NONE). */
void sn_prov_esp_console_start(void);

/* Anchor: the company ID its nRF reported (0 = nRF not provisioned). Adopts
 * it (role anchor) and reboots if it differs from what is stored. */
void sn_prov_esp_from_nrf(uint16_t company);
