#include "dng_task_retirement.h"

bool dng_task_is_dormant(const struct dng_task_kernel *kernel, uint32_t task)
{
    uint32_t info[8] = {0};
    if (!kernel || !kernel->current_task || !kernel->query_task || !task)
        return false;
    uint32_t caller = kernel->current_task();
    return caller && caller != task && kernel->query_task(task, info) == 0 &&
           info[3] == 16;
}

bool dng_delete_dormant_task(const struct dng_task_kernel *kernel, uint32_t task)
{
    return kernel && kernel->delete_task && dng_task_is_dormant(kernel, task) &&
           kernel->delete_task(task) == 0;
}

bool dng_task_is_absent(const struct dng_task_kernel *kernel, uint32_t task)
{
    uint32_t info[8] = {0};
    return kernel && kernel->query_task && task && kernel->nonexistent_result < 0 &&
           kernel->query_task(task, info) == kernel->nonexistent_result;
}

const struct dng_task_kernel dng_fpl302_task_kernel = {
    .current_task = (uint32_t (*)(void))(uintptr_t)0xc0016b0cu,
    .query_task = (int32_t (*)(uint32_t, uint32_t *))(uintptr_t)0xc01f54ccu,
    .delete_task = (int32_t (*)(uint32_t))(uintptr_t)0xc01f51fcu,
    .nonexistent_result = -42,
};
