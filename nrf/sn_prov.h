/* SafeNet provisioning on the nRF (anchor_nrf and wearable_voice).
 *
 * The company ID, the board's ID and (wearable) its voice key live in Zephyr
 * settings under "snprov/", written by the totem over the USB console; see
 * sn_prov/sn_prov_proto.h. Unprovisioned boards use the build-time values:
 * SN_COMPANY_ID, CONFIG_SN_ANCHOR_ID / CONFIG_SN_WEARABLE_ID, CONFIG_CIS_DEV_KEY.
 */
#ifndef SN_PROV_H
#define SN_PROV_H

#include <stdbool.h>
#include <stdint.h>

/* Loads the stored identity. Idempotent; every getter calls it. Safe before
 * or after the app's own settings_load(). */
void sn_prov_load(void);

bool sn_prov_is_provisioned(void);
uint16_t sn_prov_company(void);   /* what goes in / is matched against sn_adv_t.company */
uint8_t sn_prov_device_id(void);  /* anchor 1-63 or wearable 64-254 */
/* Wearable: the provisioned AES-128 voice key. False = none stored (use the
 * build's CONFIG_CIS_DEV_KEY). */
bool sn_prov_voice_key(uint8_t key[16]);

/* Feed every console character here before treating it as a single-key test
 * command. A line that starts with 'S' is collected and run as a provisioning
 * command on Enter; while that happens this returns true (the key is ours). */
bool sn_prov_console_char(int ch);

#endif
