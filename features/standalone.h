/* Shared parts of standalone fp L 3.02 feature BINs: the loader's service
 * table, menu rows, hooks, card files and a background task.
 * Everything lives in RAM; the loader restores every claimed word. */
#ifndef FPL_STANDALONE_H
#define FPL_STANDALONE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CALL(type, address) ((type)(uintptr_t)(address))
#define WORD(address) (*(volatile uint32_t *)(uintptr_t)(address))
/* For code that is not worth any speed. */
#define SMALL __attribute__((minsize, noinline, unused))
#define BYTE(address) (*(volatile uint8_t *)(uintptr_t)(address))

/* ROW_ACTION also opens a list of choices, an empty one: see menu.h. */
enum { ROW_JUMP = 1, ROW_TOGGLE = 2, ROW_LIST = 3, ROW_ACTION = 4, EXCLUSIVE = 2 };
struct row {
    uint16_t kind, n_choices;       /* a list has at most 3 choices */
    const char *title, *value;
    int (*get)(void *);
    int (*set)(void *, int);
    const char *const *choices;
    int (*open)(void *);
    void *arg;
};
struct service {
    uint32_t version, boot_id;
    int (*claim)(const struct service *, uint32_t, uint32_t, const void *, uint32_t);
    uint32_t other[12];
    void *(*find)(const struct service *, uint32_t);
    int (*page_add)(const struct service *, const struct row *);
    void (*page_refresh)(const struct service *, int);
    uint32_t (*page_count)(const struct service *);
    const struct row *(*page_row)(const struct service *, uint32_t);
    uint32_t more[4];
    int (*borrow)(const struct service *, const void *, const void *);
};
#if UINTPTR_MAX == UINT32_MAX
_Static_assert(offsetof(struct service, find) == 60 && offsetof(struct service, page_add) == 64 &&
               offsetof(struct service, borrow) == 96, "service offsets changed");
#endif

/* standalone.S */
extern int fpl_task_start(void (*)(void *), void *);

static inline void flush(void)
{
    CALL(void (*)(void), 0xc000e91cu)();    /* clean and invalidate data */
    CALL(void (*)(void), 0xc000eabcu)();    /* instructions */
}
static inline uint32_t microseconds(void) { return CALL(uint32_t (*)(void), 0xc0029320u)(); }

/* Replace the first two instructions of a function by a jump. */
static SMALL bool jump(const struct service *svc, uint32_t address, const uint32_t *stock, void *to)
{
    if (svc->claim(svc, address, 8, stock, EXCLUSIVE) != 0) return false;
    volatile uint32_t *at = (volatile uint32_t *)(uintptr_t)address;
    uint32_t flags;
    __asm__ volatile("mrs %0, cpsr\n cpsid i" : "=r"(flags) :: "memory");
    at[1] = (uint32_t)(uintptr_t)to;
    at[0] = 0xe51ff004u;                    /* ldr pc, [pc, #-4] */
    flush();
    __asm__ volatile("msr cpsr_c, %0" :: "r"(flags) : "memory");
    return true;
}

/* Card files and anything else that may block, away from the caller. */
struct worker {
    uint32_t file[64];                      /* the firmware's file object, 8-byte aligned */
    void (*run)(void *, uint32_t jobs);
    void *context;
    uint32_t jobs, running;
};
/* Memory of the camera's own, for what would not fit into a feature file's 64 KB: its
 * big heap, where the loader puts the files themselves, through the same view of it.
 * Cleared; kept until power-off. 0 when there is none. */
static SMALL void *spare(uint32_t bytes)
{
    const uint32_t raw = CALL(uint32_t (*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t), 0xc001d038u)(CALL(uint32_t (*)(uint32_t), 0xc001cf78u)(0), bytes + 64, 0, 0, 0);
    if (raw < 0x40000000u || raw > 0x80000000u - 64 - bytes) return 0;
    volatile uint32_t *const p = (volatile uint32_t *)(uintptr_t)(((raw + 63) & ~63u) + 0x80000000u);
    for (uint32_t i = 0; i < bytes / 4; i++) p[i] = 0;
    return (void *)(uintptr_t)p;
}
static SMALL bool card_file(struct worker *w, const char *path, void *data, uint32_t bytes, bool writing)
{
    const uintptr_t manager = CALL(uintptr_t (*)(void), 0xc04408b8u)();
    const uintptr_t volume = manager ? CALL(uintptr_t (*)(uintptr_t, uint32_t), 0xc04408f8u)(manager, 0) : 0;
    if (!volume) return false;
    for (unsigned i = 0; i < 64; i++) w->file[i] = 0;
    CALL(void (*)(void *, uintptr_t), 0xc03660a8u)(w->file, volume);
    uint32_t got = 0;
    bool ok = CALL(uint32_t (*)(void *, const char *, uint32_t), 0xc03661c8u)(w->file, path, writing ? 7 : 1) != 0;
    if (ok) {
        if (writing) ok = CALL(uint32_t (*)(void *, const void *, uint32_t), 0xc0366300u)(w->file, data, bytes) != 0;
        else ok = CALL(uint32_t (*)(void *, void *, uint32_t, uint32_t *), 0xc0366278u)(w->file, data, bytes, &got) != 0 && got == bytes;
        CALL(void (*)(void *), 0xc0366238u)(w->file);
    }
    CALL(void (*)(void *, uint32_t), 0xc03660e8u)(w->file, 2);
    return ok;
}
static SMALL void worker_task(void *context)
{
    struct worker *w = context;
    for (;;) {
        const uint32_t jobs = __atomic_exchange_n(&w->jobs, 0, __ATOMIC_ACQ_REL);
        if (jobs) { w->run(w->context, jobs); continue; }
        __atomic_store_n(&w->running, 0, __ATOMIC_SEQ_CST);
        if (!__atomic_load_n(&w->jobs, __ATOMIC_SEQ_CST) ||
            __atomic_exchange_n(&w->running, 1, __ATOMIC_SEQ_CST)) break;
    }
    CALL(void (*)(void), 0xc01f52d4u)();    /* end this task */
}
static SMALL void request(struct worker *w, uint32_t job)
{
    __atomic_fetch_or(&w->jobs, job, __ATOMIC_SEQ_CST);
    if (!__atomic_exchange_n(&w->running, 1, __ATOMIC_SEQ_CST) && fpl_task_start(worker_task, w) <= 0)
        __atomic_store_n(&w->running, 0, __ATOMIC_SEQ_CST);
}
/* FNV-1a over words, the last word of a settings file. */
static SMALL uint32_t checksum(const uint32_t *w, unsigned words)
{
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < words; i++) h = (h ^ w[i]) * 16777619u;
    return h;
}
#endif
