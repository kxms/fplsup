/* Optional connection between COL-Share and the per-LUT settings owner. */
#define ADJ_EVENTS_ID 0x5645444cu /* LDEV */

struct adj_color_events {
    uint32_t magic;
    void (*closed)(void *);
    void *context;
};
