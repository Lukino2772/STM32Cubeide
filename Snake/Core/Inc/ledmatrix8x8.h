#ifndef PD_LEDMATRIX8X8_H
#define PD_LEDMATRIX8X8_H
#include "pd_bus.h"
#define PD_LED8_TEXT_MAX 64U
/* Bit x of row[y] is pixel (x,y); origin upper left. */
typedef struct { uint8_t row[8]; } pd_led8_frame_t;
/* Masks represent physical GPIO levels, bit i = logical line i.
 * Synchronous, bounded, non-reentrant callbacks; no other pin owner. */
typedef struct {
    void *ctx;
    void (*rows)(void *, uint8_t);
    void (*cols)(void *, uint8_t);
    bool row_high, col_high;
    uint16_t row_us, blank_us;
} pd_led8_gpio_t;
typedef struct {
    pd_led8_gpio_t io;
    pd_led8_frame_t front, pending;
    uint32_t slot_us;
    uint16_t off_us;
    uint8_t row, brightness, phase;
    bool initialized, running, pending_valid;
} pd_led8_t;
/* Single serialized owner for all handle operations. Stop before reinit.
 * init accepts fresh storage; invalid inputs leave it untouched. */
pd_status_t pd_led8_init(pd_led8_t *, const pd_led8_gpio_t *);
pd_status_t pd_led8_start(pd_led8_t *, uint32_t now_us);
pd_status_t pd_led8_stop(pd_led8_t *);
pd_status_t pd_led8_present(pd_led8_t *, const pd_led8_frame_t *);
pd_status_t pd_led8_brightness(pd_led8_t *, uint8_t level);
pd_status_t pd_led8_service(pd_led8_t *, uint32_t now_us);
pd_status_t pd_led8_clear(pd_led8_frame_t *, bool on);
pd_status_t pd_led8_pixel(pd_led8_frame_t *, uint8_t x, uint8_t y, bool on);
pd_status_t pd_led8_get(const pd_led8_frame_t *, uint8_t x, uint8_t y, bool *on);
pd_status_t pd_led8_line(pd_led8_frame_t *, uint8_t x0, uint8_t y0,
                         uint8_t x1, uint8_t y1, bool on);
pd_status_t pd_led8_rect(pd_led8_frame_t *, uint8_t x0, uint8_t y0,
                         uint8_t x1, uint8_t y1, bool filled, bool on);
/* Clipped, alias-safe bitmap. Opaque replaces source rectangle; otherwise OR. */
pd_status_t pd_led8_blit(pd_led8_frame_t *, const pd_led8_frame_t *,
                         int16_t x, int16_t y, bool opaque);
pd_status_t pd_led8_shift(pd_led8_frame_t *, int16_t dx, int16_t dy);
pd_status_t pd_led8_rotate(pd_led8_frame_t *, uint8_t clockwise_quarters);
pd_status_t pd_led8_flip(pd_led8_frame_t *, bool horizontal);
pd_status_t pd_led8_invert(pd_led8_frame_t *);
/* 5x7 glyph, lowercase maps to uppercase, unsupported bytes show '?'. */
pd_status_t pd_led8_char(pd_led8_frame_t *, char ch, int16_t x, int16_t y, bool opaque);
typedef struct {
    char text[PD_LED8_TEXT_MAX];
    uint32_t last_ms;
    uint16_t length, offset, step_ms;
    bool right, loop, ready, dirty, done;
} pd_led8_scroll_t;
/* Copies exactly len bytes (1..64); no allocation or NUL requirement.
 * Scroll starts/ends blank. tick returns EBUSY if no new frame is due. */
pd_status_t pd_led8_scroll_start(pd_led8_scroll_t *, const char *, size_t len,
    uint16_t step_ms, bool right, bool loop, uint32_t now_ms);
pd_status_t pd_led8_scroll_tick(pd_led8_scroll_t *, uint32_t now_ms, pd_led8_frame_t *);
#endif
