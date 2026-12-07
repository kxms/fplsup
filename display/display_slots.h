#ifndef FPL_DISPLAY_SLOTS_H
#define FPL_DISPLAY_SLOTS_H

#include "menu_settings.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

enum {
    FPL_DISPLAY_SLOT_SETS = 2u,
    FPL_DISPLAY_SLOT_CUSTOMS = 4u,
    FPL_DISPLAY_SLOT_COUNT = FPL_DISPLAY_SLOT_SETS * FPL_DISPLAY_SLOT_CUSTOMS,
    FPL_DISPLAY_SLOT_NONE = 0xFFu,
    FPL_DISPLAY_CFG_MAGIC = 0x50534446u, /* "FDSP" */
    FPL_DISPLAY_CFG_VERSION = 1u,
    FPL_DISPLAY_CFG_WORDS = 5u,
    FPL_DISPLAY_SAVE_STABLE_TICKS = 40u,
    FPL_DISPLAY_SAVE_MAX_FAILURES = 5u,
};

struct fpl_display_slots_ops {
    void *context;
    uint32_t (*read_set)(void *context);
    uint32_t (*read_live_custom)(void *context);
    uint32_t (*read_editing_custom)(void *context);
    bool (*is_recording)(void *context);
    bool (*menu_ready)(void *context);
    bool (*read_ui_value)(void *context, enum fpl_display_menu_control control, uint32_t *value);
    void (*post_ui_value)(void *context, enum fpl_display_menu_control control, uint32_t value);
    bool (*publish_live)(void *context, const struct fpl_display_menu_settings *settings);
    bool (*read_config)(void *context, uint32_t words[FPL_DISPLAY_CFG_WORDS]);
    bool (*write_config)(void *context, const uint32_t words[FPL_DISPLAY_CFG_WORDS]);
    void (*request_relayout)(void *context);
};

struct fpl_display_slots {
    struct fpl_display_slots_ops ops;
    uint32_t feature_mask;
    struct fpl_display_menu_settings slots[FPL_DISPLAY_SLOT_COUNT];
    struct fpl_display_menu_settings saved[FPL_DISPLAY_SLOT_COUNT];
    atomic_uint cached_set;
    /* Single-writer seqlocks using only atomic_load/atomic_store (no LDREX/STREX). */
    atomic_uint edit_seq[3];
    atomic_uint edit_token[3];
    uint32_t seen_edit_seq[3];
    atomic_uint push_seq[3];
    atomic_uint push_token[3];
    uint32_t consumed_push_seq[3];
    uint8_t applied_live_key;
    uint8_t last_edit_key;
    uint32_t applied_live_flags;
    bool live_published;
    bool relayout_followup;
    bool dirty;
    uint32_t save_stable_ticks;
    uint32_t save_failures;
};

void fpl_display_slots_encode(const struct fpl_display_menu_settings slots[FPL_DISPLAY_SLOT_COUNT],
                              uint32_t words[FPL_DISPLAY_CFG_WORDS]);
bool fpl_display_slots_decode(const uint32_t words[FPL_DISPLAY_CFG_WORDS],
                              struct fpl_display_menu_settings slots[FPL_DISPLAY_SLOT_COUNT]);

void fpl_display_slots_init(struct fpl_display_slots *state,
                            const struct fpl_display_slots_ops *ops,
                            uint32_t feature_mask);
bool fpl_display_slots_load(struct fpl_display_slots *state);
bool fpl_display_slots_on_select(struct fpl_display_slots *state,
                                 enum fpl_display_menu_control control,
                                 uint32_t selection);
void fpl_display_slots_poll(struct fpl_display_slots *state);

#endif
