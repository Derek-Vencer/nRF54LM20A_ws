#ifndef NRF54LM20A_RGB_PHYSICAL_MAP_H
#define NRF54LM20A_RGB_PHYSICAL_MAP_H
#include "rgb_fx.h"
#define RGB_PHYSICAL_COUNT 162u
#define RGB_TRIGGER_COUNT 110u
#define RGB_GLOBAL_X_MAX 4095u
#define RGB_GLOBAL_Y_MAX 1318u
struct rgb_physical_position {
    uint16_t x,y;
    uint8_t r,s,position_valid,trigger_valid;
};
extern const struct rgb_physical_position rgb_physical_map[FX_CHIPS][FX_GROUPS][FX_SWITCHES];
const char *rgb_physical_map_id(void);
bool rgb_physical_map_valid(void);
unsigned int rgb_wave_hue(unsigned int x,unsigned int phase);
uint32_t rgb_physical_distance(unsigned int x0,unsigned int y0,unsigned int x1,unsigned int y1);
#endif
