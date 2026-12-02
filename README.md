# safenet-common

Code that more than one SafeNet device has to agree on. Each device repo checks
this repo out at `common/` as a git submodule, pinned to a commit, so the root,
the anchors, the wearables and the Pi can only be built against a protocol they
share.

| Path | What | Used by |
|---|---|---|
| `safenet_proto.h` | Wire format: every frame type and payload on BLE, UART and the mesh | all firmware, mirrored in the Pi's Python |
| `sn_link.h` | UART framing: COBS + CRC16, `0x00` delimited | anchor nRF ↔ anchor ESP, root ↔ Pi |
| `sn_prov/` | Provisioning line protocol (`SN?`, `SN SET …`, `SN ESP …` for an anchor's ESP32 through its nRF) and its plain-C parser | nRF, ESP and the Pi's setup tool |
| `nrf/` | Zephyr code shared by the wearable and the anchor nRF: TX power, provisioning storage | safenet-wearable, safenet-anchor/nrf |
| `esp/sn_esp_core/` | ESP-IDF component: Wi-Fi mesh, LED, `app_main`, ESP provisioning | safenet-root, safenet-anchor/esp |
| `tests/` | Host tests (`tests/run.sh`) | — |

## The ESP core and the two images

The root and the anchor's ESP32 run **different images built from one core**.
`sn_esp_core` brings up Wi-Fi and the mesh and then calls `sn_image_start()`.
Each image defines that and `sn_image_is_root`:

- safenet-root: `sn_image_is_root = true`, `sn_image_start()` → `root_start()`
- safenet-anchor/esp: `sn_image_is_root = false`, `sn_image_start()` → `anchor_start()`

The image is the role. There is no `CONFIG_SN_ROOT_MAC`: flash the root image
on the root. A provisioning `SN SET … role=` that doesn't match the image is
refused.

The mesh options (`SN_MESH_*`) are defined once here, so the root and the anchors
are always configured from the same Kconfig. They must still be **set** to the
same values (channel, mesh ID, HT20) in both images' sdkconfig.

## Using it from a device repo

```sh
git submodule update --init common        # after cloning a device repo
```

- Zephyr apps add the sources by path, e.g.
  `${CMAKE_CURRENT_SOURCE_DIR}/../common/nrf/sn_txpower.c`, and put `common/`
  and `common/nrf` on the include path.
- ESP-IDF projects set `EXTRA_COMPONENT_DIRS` to `<repo>/common/esp` and
  `REQUIRES sn_esp_core`.

## Changing the protocol

A change here changes what the devices say to each other, so:

1. Change it here and run `tests/run.sh`.
2. Update every device repo that uses it: bump its `common/` submodule
   (`git -C common pull && git add common`) in the same PR as the code that
   needs it.
3. Flash in the order the change needs. A new field the root reads goes to
   the root first (see the battery-report change).

Keep old devices working where it's cheap. `sn_nrf_status_t` grew from 8 to 10
bytes and both sizes are accepted: see `SN_NRF_STATUS_LEN_V1`.
