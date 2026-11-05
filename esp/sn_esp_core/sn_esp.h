#pragma once
/* Shared state between the mesh core (main.c) and the two roles. */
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

void anchor_start(void); /* UART from the nRF <-> mesh <-> root */
void anchor_nrf_send(const void *body, size_t n); /* frames and queues one body to the nRF */
void root_start(void);   /* mesh -> wearable table -> USB console */
