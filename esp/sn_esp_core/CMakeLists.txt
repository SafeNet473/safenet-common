# SafeNet ESP core: mesh, LED, app_main and provisioning, shared by the root
# image (safenet-root) and the anchor's ESP image (safenet-anchor/esp). Pulled
# in with EXTRA_COMPONENT_DIRS <common>/esp and REQUIRES sn_esp_core.
# The common repo root is public so the images also get safenet_proto.h,
# sn_link.h and sn_prov/.
idf_component_register(SRCS "sn_esp_core.c" "sn_prov_esp.c" "../../sn_prov/sn_prov_parse.c"
                    INCLUDE_DIRS "." "../.."
                    PRIV_REQUIRES esp_driver_uart esp_driver_gpio esp_wifi esp_netif
                                  esp_event nvs_flash esp_timer)
