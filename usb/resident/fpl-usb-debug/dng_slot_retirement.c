#include "dng_slot_retirement.h"

bool dng_retire_slot(struct dng_retirement *retirement, uint32_t task,
                     const struct dng_retirement_ops *ops, void *context)
{
    if (!retirement || !ops || !task ||
        (retirement->task && retirement->task != task))
        return false;
    if (retirement->state == DNG_RELEASED)
        return true;
    if (retirement->state == DNG_LIVE) {
        if (!ops->drained_and_quiet || !ops->task_dormant || !ops->delete_task ||
            !ops->drained_and_quiet(context) || !ops->task_dormant(context, task) ||
            !ops->delete_task(context, task))
            return false;
        retirement->task = task;
        retirement->state = DNG_TASK_DELETED;
    }
    if (retirement->state != DNG_TASK_DELETED || retirement->task != task || !ops->task_absent || !ops->references_clear ||
        !ops->release_image || !ops->task_absent(context, task) ||
        !ops->references_clear(context))
        return false;
    enum dng_image_release_result result = ops->release_image(context);
    if (result == DNG_IMAGE_UNCHANGED)
        return false;
    if (result != DNG_IMAGE_FREED) {
        retirement->state = DNG_QUARANTINED;
        return false;
    }
    retirement->state = DNG_RELEASED;
    return true;
}
