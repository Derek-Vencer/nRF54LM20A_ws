#ifndef NRF54LM20A_CHROMA_H
#define NRF54LM20A_CHROMA_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#define CHROMA_GCC_LAB 16u
#define CHROMA_MAX_OPS 496u
#define CHROMA_STATIC_MAX_PERCENT 100u
#define CHROMA_STATIC_SCOPE_ALL 7u
#define CHROMA_MULTI_MAX 16u
#define CHROMA_LED_LOAD_LIMIT 74205u
struct chroma_op { uint8_t reg, value; bool read; };
struct chroma_plan { struct chroma_op ops[CHROMA_MAX_OPS]; size_t count; };
int chroma_pwm_location(unsigned int switches,unsigned int sw,unsigned int cs,uint8_t *page,uint8_t *reg);
int chroma_media_address(const uint8_t addresses[4],uint8_t ack,uint8_t *address);
int chroma_reset_plan(struct chroma_plan *p);
int chroma_pixel_plan(struct chroma_plan *p,unsigned int switches,unsigned int sw,unsigned int group,
                      uint8_t red,uint8_t green,uint8_t blue);
unsigned int chroma_static_count(uint8_t scope);
bool chroma_static_populated(unsigned int chip,unsigned int sw,unsigned int group);
uint8_t chroma_scale(uint8_t pwm,uint8_t percent);
uint32_t chroma_static_load(uint8_t scope,uint8_t r,uint8_t g,uint8_t b,uint8_t pct);
bool chroma_multi_count_valid(unsigned int count);
/* Requires successful chip reset; writes only selected nonzero PWM values.
 * Verification checks every PWM high byte, including unused positions. */
int chroma_frame_plan(struct chroma_plan *p,unsigned int chip,unsigned int count,
                      uint8_t red,uint8_t green,uint8_t blue,bool verify);
int chroma_static_plan(struct chroma_plan *p,unsigned int chip,uint8_t red,uint8_t green,uint8_t blue,uint8_t percent);
int chroma_static_enable_plan(struct chroma_plan *p,unsigned int chip);
int chroma_update_plan(struct chroma_plan *p,unsigned int chip);
#endif
