#ifndef DNG_TASK_RETIREMENT_H
#define DNG_TASK_RETIREMENT_H
#include <stdbool.h>
#include <stdint.h>
struct dng_task_kernel {
    uint32_t (*current_task)(void);
    int32_t (*query_task)(uint32_t task, uint32_t info[8]);
    int32_t (*delete_task)(uint32_t task);
    int32_t nonexistent_result;
};

bool dng_task_is_dormant(const struct dng_task_kernel *, uint32_t);
bool dng_delete_dormant_task(const struct dng_task_kernel *, uint32_t);
bool dng_task_is_absent(const struct dng_task_kernel *, uint32_t);

extern const struct dng_task_kernel dng_fpl302_task_kernel;
#endif
