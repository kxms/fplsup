#include "display_slots.h"

static uint32_t token_pack(uint8_t key, uint32_t selection)
{
    return 0x80000000u | ((uint32_t)key << 8) | (selection & 0xFFu);
}

static void seqlock_write(atomic_uint *seq, atomic_uint *val, uint32_t token)
{
    const uint32_t s = atomic_load_explicit(seq, memory_order_relaxed);
    atomic_store_explicit(seq, s + 1u, memory_order_seq_cst);
    atomic_store_explicit(val, token, memory_order_seq_cst);
    atomic_store_explicit(seq, s + 2u, memory_order_seq_cst);
}

static bool seqlock_read(const atomic_uint *seq, const atomic_uint *val,
                         uint32_t seen_seq, uint32_t *out_seq, uint32_t *out_val)
{
    for (unsigned attempt = 0u; attempt < 4u; ++attempt) {
        const uint32_t before = atomic_load_explicit(seq, memory_order_seq_cst);
        if (before & 1u)
            continue;
        if (before == seen_seq)
            return false;
        const uint32_t value = atomic_load_explicit(val, memory_order_seq_cst);
        const uint32_t after = atomic_load_explicit(seq, memory_order_seq_cst);
        if (before == after) {
            *out_seq = after;
            *out_val = value;
            return true;
        }
    }
    return false;
}

static bool valid_selection(enum fpl_display_menu_control control, uint32_t selection)
{
    switch (control) {
    case FPL_DISPLAY_MENU_FLIP:
    case FPL_DISPLAY_MENU_DESQUEEZE:
        return selection <= 3u;
    case FPL_DISPLAY_MENU_TAP_ZOOM:
        return selection <= 1u;
    default:
        return false;
    }
}

static uint32_t slots_checksum(const uint32_t words[FPL_DISPLAY_CFG_WORDS])
{
    return words[0] ^ words[1] ^ words[2] ^ words[3] ^ 0xFFFFFFFFu;
}

static bool slots_equal(const struct fpl_display_menu_settings *a,
                        const struct fpl_display_menu_settings *b)
{
    return a->squeeze_milli == b->squeeze_milli && a->flags == b->flags;
}

void fpl_display_slots_encode(const struct fpl_display_menu_settings slots[FPL_DISPLAY_SLOT_COUNT],
                              uint32_t words[FPL_DISPLAY_CFG_WORDS])
{
    if (!slots || !words)
        return;
    words[0] = FPL_DISPLAY_CFG_MAGIC;
    words[1] = FPL_DISPLAY_CFG_VERSION;
    words[2] = 0u;
    words[3] = 0u;
    for (unsigned slot = 0; slot < FPL_DISPLAY_SLOT_COUNT; ++slot) {
        uint32_t flip_sel = 0u, desqueeze_sel = 0u, tap_sel = 0u;
        (void)fpl_display_menu_selection_get(&slots[slot], FPL_DISPLAY_MENU_FLIP, &flip_sel);
        (void)fpl_display_menu_selection_get(&slots[slot], FPL_DISPLAY_MENU_DESQUEEZE, &desqueeze_sel);
        (void)fpl_display_menu_selection_get(&slots[slot], FPL_DISPLAY_MENU_TAP_ZOOM, &tap_sel);
        const uint32_t packed = (flip_sel & 3u) | ((desqueeze_sel & 3u) << 2) | ((tap_sel & 1u) << 4);
        const unsigned word_index = slot < 4u ? 2u : 3u;
        words[word_index] |= packed << ((slot & 3u) * 8u);
    }
    words[4] = slots_checksum(words);
}

bool fpl_display_slots_decode(const uint32_t words[FPL_DISPLAY_CFG_WORDS],
                              struct fpl_display_menu_settings slots[FPL_DISPLAY_SLOT_COUNT])
{
    if (!words || !slots)
        return false;
    if (words[0] != FPL_DISPLAY_CFG_MAGIC || words[1] != FPL_DISPLAY_CFG_VERSION ||
        words[4] != slots_checksum(words))
        return false;
    struct fpl_display_menu_settings decoded[FPL_DISPLAY_SLOT_COUNT];
    for (unsigned slot = 0; slot < FPL_DISPLAY_SLOT_COUNT; ++slot) {
        const unsigned word_index = slot < 4u ? 2u : 3u;
        const uint32_t packed = (words[word_index] >> ((slot & 3u) * 8u)) & 0xFFu;
        if (packed & ~0x1Fu)
            return false;
        fpl_display_menu_defaults(&decoded[slot]);
        if (!fpl_display_menu_select(&decoded[slot], FPL_DISPLAY_MENU_FLIP, packed & 3u) ||
            !fpl_display_menu_select(&decoded[slot], FPL_DISPLAY_MENU_DESQUEEZE, (packed >> 2) & 3u) ||
            !fpl_display_menu_select(&decoded[slot], FPL_DISPLAY_MENU_TAP_ZOOM, (packed >> 4) & 1u))
            return false;
    }
    for (unsigned slot = 0; slot < FPL_DISPLAY_SLOT_COUNT; ++slot)
        slots[slot] = decoded[slot];
    return true;
}

void fpl_display_slots_init(struct fpl_display_slots *state,
                            const struct fpl_display_slots_ops *ops,
                            uint32_t feature_mask)
{
    if (!state)
        return;
    *state = (struct fpl_display_slots){0};
    if (ops)
        state->ops = *ops;
    state->feature_mask = feature_mask;
    for (unsigned slot = 0; slot < FPL_DISPLAY_SLOT_COUNT; ++slot) {
        fpl_display_menu_defaults(&state->slots[slot]);
        state->saved[slot] = state->slots[slot];
    }
    atomic_init(&state->cached_set, 0u);
    for (unsigned i = 0; i < 3u; ++i) {
        atomic_init(&state->edit_seq[i], 0u);
        atomic_init(&state->edit_token[i], 0u);
        atomic_init(&state->push_seq[i], 0u);
        atomic_init(&state->push_token[i], 0u);
    }
    state->applied_live_key = FPL_DISPLAY_SLOT_NONE;
    state->last_edit_key = FPL_DISPLAY_SLOT_NONE;
}

bool fpl_display_slots_load(struct fpl_display_slots *state)
{
    if (!state || !state->ops.read_config)
        return false;
    uint32_t words[FPL_DISPLAY_CFG_WORDS] = {0};
    struct fpl_display_menu_settings loaded[FPL_DISPLAY_SLOT_COUNT];
    if (!state->ops.read_config(state->ops.context, words) ||
        !fpl_display_slots_decode(words, loaded))
        return false;
    for (unsigned slot = 0; slot < FPL_DISPLAY_SLOT_COUNT; ++slot) {
        state->slots[slot] = loaded[slot];
        state->saved[slot] = loaded[slot];
    }
    state->dirty = false;
    state->save_stable_ticks = 0u;
    state->save_failures = 0u;
    return true;
}

bool fpl_display_slots_on_select(struct fpl_display_slots *state,
                                 enum fpl_display_menu_control control,
                                 uint32_t selection)
{
    if (!state || control > FPL_DISPLAY_MENU_TAP_ZOOM || !valid_selection(control, selection))
        return false;
    if (!state->ops.read_editing_custom)
        return true;
    const uint32_t editing = state->ops.read_editing_custom(state->ops.context);
    /* Startup variable registration calls select while no custom is open. */
    if (editing >= FPL_DISPLAY_SLOT_CUSTOMS)
        return true;
    const uint32_t set = atomic_load_explicit(&state->cached_set, memory_order_acquire);
    if (set >= FPL_DISPLAY_SLOT_SETS)
        return true;
    const uint8_t key = (uint8_t)(set * FPL_DISPLAY_SLOT_CUSTOMS + editing);
    const uint32_t expected = token_pack(key, selection);
    uint32_t seq = 0u, push_val = 0u;
    if (seqlock_read(&state->push_seq[control], &state->push_token[control],
                     state->consumed_push_seq[control], &seq, &push_val)) {
        state->consumed_push_seq[control] = seq;
        if (push_val == expected)
            return true;
    }
    seqlock_write(&state->edit_seq[control], &state->edit_token[control], expected);
    return true;
}

void fpl_display_slots_poll(struct fpl_display_slots *state)
{
    if (!state || !state->ops.read_set || !state->ops.read_live_custom)
        return;
    const uint32_t set = state->ops.read_set(state->ops.context);
    if (set >= FPL_DISPLAY_SLOT_SETS)
        return;
    atomic_store_explicit(&state->cached_set, set, memory_order_release);

    const uint32_t live_custom = state->ops.read_live_custom(state->ops.context);
    const uint8_t live_key = live_custom < FPL_DISPLAY_SLOT_CUSTOMS
        ? (uint8_t)(set * FPL_DISPLAY_SLOT_CUSTOMS + live_custom)
        : FPL_DISPLAY_SLOT_NONE;

    for (unsigned c = 0; c < 3u; ++c) {
        uint32_t seq = 0u, token = 0u;
        if (!seqlock_read(&state->edit_seq[c], &state->edit_token[c],
                          state->seen_edit_seq[c], &seq, &token))
            continue;
        state->seen_edit_seq[c] = seq;
        if (!(token & 0x80000000u) || !(state->feature_mask & (1u << c)))
            continue;
        const uint8_t key = (uint8_t)((token >> 8) & 0xFFu);
        const uint32_t selection = token & 0xFFu;
        const enum fpl_display_menu_control control = (enum fpl_display_menu_control)c;
        if (key >= FPL_DISPLAY_SLOT_COUNT || !valid_selection(control, selection))
            continue;
        uint32_t old_selection = 0u;
        (void)fpl_display_menu_selection_get(&state->slots[key], control, &old_selection);
        if (fpl_display_menu_select(&state->slots[key], control, selection) &&
            old_selection != selection) {
            state->dirty = true;
            state->save_stable_ticks = 0u;
            state->save_failures = 0u;
            if (key == live_key)
                state->live_published = false;
        }
    }

    if (state->relayout_followup) {
        state->relayout_followup = false;
        if (state->ops.request_relayout)
            state->ops.request_relayout(state->ops.context);
    }

    if (live_key < FPL_DISPLAY_SLOT_COUNT &&
        (!state->live_published || live_key != state->applied_live_key) &&
        state->ops.publish_live) {
        const struct fpl_display_menu_settings masked = fpl_display_menu_mask_features(
            &state->slots[live_key], state->feature_mask);
        if (state->ops.publish_live(state->ops.context, &masked)) {
            const uint8_t prev_key = state->applied_live_key;
            const uint32_t prev_flags = state->applied_live_flags;
            state->applied_live_key = live_key;
            state->applied_live_flags = masked.flags;
            state->live_published = true;
            const bool need_relayout = prev_key != FPL_DISPLAY_SLOT_NONE ||
                                       masked.flags != 0u ||
                                       masked.squeeze_milli != 1000u;
            if (need_relayout && state->ops.request_relayout) {
                state->ops.request_relayout(state->ops.context);
                state->relayout_followup = (prev_flags & 3u) != 0u &&
                                           (masked.flags & 3u) != 0u &&
                                           (prev_flags & 3u) != (masked.flags & 3u);
            } else {
                state->relayout_followup = false;
            }
        }
    }

    if (state->ops.menu_ready && state->ops.menu_ready(state->ops.context) &&
        state->ops.read_editing_custom) {
        const uint32_t editing = state->ops.read_editing_custom(state->ops.context);
        const uint8_t edit_key = editing < FPL_DISPLAY_SLOT_CUSTOMS
            ? (uint8_t)(set * FPL_DISPLAY_SLOT_CUSTOMS + editing)
            : FPL_DISPLAY_SLOT_NONE;
        if (edit_key != state->last_edit_key) {
            state->last_edit_key = edit_key;
            if (edit_key == FPL_DISPLAY_SLOT_NONE) {
                for (unsigned c = 0; c < 3u; ++c)
                    seqlock_write(&state->push_seq[c], &state->push_token[c], 0u);
            } else {
                for (unsigned c = 0; c < 3u; ++c) {
                    if (!(state->feature_mask & (1u << c)))
                        continue;
                    const enum fpl_display_menu_control control = (enum fpl_display_menu_control)c;
                    uint32_t want = 0u;
                    if (!fpl_display_menu_selection_get(&state->slots[edit_key], control, &want))
                        continue;
                    uint32_t current = 0u;
                    const bool have_ui = state->ops.read_ui_value &&
                        state->ops.read_ui_value(state->ops.context, control, &current);
                    if ((!have_ui || current != want) && state->ops.post_ui_value) {
                        seqlock_write(&state->push_seq[c], &state->push_token[c],
                                      token_pack(edit_key, want));
                        state->ops.post_ui_value(state->ops.context, control, want);
                    } else {
                        seqlock_write(&state->push_seq[c], &state->push_token[c], 0u);
                    }
                }
            }
        }
    }

    if (state->dirty) {
        bool all_match = true;
        for (unsigned slot = 0; slot < FPL_DISPLAY_SLOT_COUNT; ++slot) {
            if (!slots_equal(&state->slots[slot], &state->saved[slot])) {
                all_match = false;
                break;
            }
        }
        if (all_match) {
            state->dirty = false;
            state->save_stable_ticks = 0u;
        } else if ((state->ops.is_recording && state->ops.is_recording(state->ops.context)) ||
                   state->save_failures >= FPL_DISPLAY_SAVE_MAX_FAILURES) {
            state->save_stable_ticks = 0u;
        } else if (++state->save_stable_ticks >= FPL_DISPLAY_SAVE_STABLE_TICKS) {
            state->save_stable_ticks = 0u;
            uint32_t record[FPL_DISPLAY_CFG_WORDS];
            uint32_t back[FPL_DISPLAY_CFG_WORDS] = {0};
            fpl_display_slots_encode(state->slots, record);
            bool ok = state->ops.write_config && state->ops.read_config &&
                state->ops.write_config(state->ops.context, record) &&
                state->ops.read_config(state->ops.context, back);
            if (ok) {
                for (unsigned i = 0; i < FPL_DISPLAY_CFG_WORDS; ++i) {
                    if (record[i] != back[i]) {
                        ok = false;
                        break;
                    }
                }
            }
            if (ok) {
                for (unsigned slot = 0; slot < FPL_DISPLAY_SLOT_COUNT; ++slot)
                    state->saved[slot] = state->slots[slot];
                state->dirty = false;
                state->save_failures = 0u;
            } else {
                ++state->save_failures;
            }
        }
    }
}
