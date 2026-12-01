#pragma once
/* Shared state between the mesh core (sn_esp_core.c) and the role's image. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

extern bool sn_is_root;
extern volatile bool sn_parent_ok;       /* anchor: joined the mesh */
extern volatile int64_t sn_parent_up_us; /* when it (re)joined */
extern volatile int sn_child_count;

/* After a (re)join the root learns the node's route ~3 s later (M2a);
 * frames sent before that are stranded. */
#define SN_SETTLE_US (5 * 1000000LL)

void sn_led_flicker(void);

/* Defined by the image, not here: the root project (safenet-root) sets
 * sn_image_is_root = true, the anchor's ESP project (safenet-anchor/esp)
 * false. sn_image_start() is the role's start, called last in app_main once
 * the mesh is up. */
extern const bool sn_image_is_root;
void sn_image_start(void);
