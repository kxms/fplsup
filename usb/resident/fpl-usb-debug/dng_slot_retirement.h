#ifndef DNG_SLOT_RETIREMENT_H
#define DNG_SLOT_RETIREMENT_H
#include <stdbool.h>
#include <stdint.h>

/* Called by the resident loader after fencing new work for this slot.
 * Callback implementations and their context must outlive the module. */
enum dng_image_release_result {
    DNG_IMAGE_UNCHANGED,
    DNG_IMAGE_FREED,
    DNG_IMAGE_UNKNOWN
};

struct dng_retirement_ops {
    bool (*drained_and_quiet)(void *);
    bool (*task_dormant)(void *, uint32_t);
    bool (*delete_task)(void *, uint32_t);
    bool (*task_absent)(void *, uint32_t);
    bool (*references_clear)(void *);
    enum dng_image_release_result (*release_image)(void *);
};

enum dng_retirement_state { DNG_LIVE, DNG_TASK_DELETED, DNG_RELEASED, DNG_QUARANTINED };

struct dng_retirement {
    enum dng_retirement_state state;
    uint32_t task;
    uint32_t slot_base, slot_generation;
};

bool dng_retire_slot(struct dng_retirement *retirement, uint32_t task,
                     const struct dng_retirement_ops *ops, void *context);

#endif
