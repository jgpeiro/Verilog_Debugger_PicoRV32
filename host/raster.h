#pragma once
#include <stdint.h>
/* estimated clocks (the RTL reports the real numbers); a line has 3120 clocks */
#define GPU_COST_ACTIVE 4
#define GPU_COST_CHAR 2
#ifdef __cplusplus
extern "C" {
#endif
int raster_line(const uint32_t *dl, const uint32_t *gd, uint16_t bg, int y, uint16_t *line);
int raster_frame(const uint32_t *dl, const uint32_t *gd, uint16_t bg, uint16_t *fb);
#ifdef __cplusplus
}
#endif
