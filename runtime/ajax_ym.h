/* Ajax YM2151 bridge: a C interface over ymfm's ym2151 (OPM). Its IRQ line is not wired on this board. */
#ifndef AJAX_YM_H
#define AJAX_YM_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void ajax_ym_reset(void);
void ajax_ym_write(uint32_t offset, uint8_t data);
uint8_t ajax_ym_read(uint32_t offset);
/* One output sample (64 input clocks): left and right. Timers advance with it. */
void ajax_ym_sample(int16_t *left, int16_t *right);
size_t ajax_ym_save(uint8_t *buffer, size_t capacity);   /* NULL buffer: size needed */
int ajax_ym_load(const uint8_t *buffer, size_t size);
#ifdef __cplusplus
}
#endif
#endif
