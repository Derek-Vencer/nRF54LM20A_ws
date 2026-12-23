#ifndef NRF54_LAMP_ARRAY_H
#define NRF54_LAMP_ARRAY_H
#include "rgb_fx.h"
#include "rgb_physical_map.h"
#include <stddef.h>
#define LAMP_ATTR 1u
#define LAMP_REQUEST 2u
#define LAMP_RESPONSE 3u
#define LAMP_MULTI 4u
#define LAMP_RANGE 5u
#define LAMP_CONTROL 6u
#define LAMP_SLOTS 8u
#define LAMP_INTERVAL_US 33333u
#define LAMP_LATENCY_US 33333u
#define LAMP_WIDTH_UM 450000u
#define LAMP_HEIGHT_UM 144835u
struct lamp_position {uint8_t chip,group,sw;};
struct lamp_array {
    struct lamp_position pos[RGB_PHYSICAL_COUNT];
    uint16_t count,selected;
    bool host;
    uint32_t frame_seq;
    struct fx_image staging,frame;
};
#define LAMP_DIAG_POINTS 5u
/* A/B/C/D/E: closest physical LEDs to TL/TR/BL/BR/center. */
bool lamp_diag_anchors(const struct lamp_array *a,uint16_t ids[LAMP_DIAG_POINTS]);
uint32_t lamp_diag_rgb(const struct lamp_array *a,const struct fx_image *image,uint16_t id);
extern const uint8_t lamp_descriptor[];
extern const uint16_t lamp_descriptor_size;
bool lamp_init(struct lamp_array *a);
void lamp_reset(struct lamp_array *a);
int lamp_get(struct lamp_array *a,uint8_t id,uint16_t len,uint8_t *buf);
int lamp_set(struct lamp_array *a,uint8_t id,uint16_t len,const uint8_t *buf);
#endif
