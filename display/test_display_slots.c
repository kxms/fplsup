#include "display_slots.h"
#include "display_slots_platform.h"
#include "menu_bridge.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

struct mock_env {
    struct fpl_display_slots slots;
    struct fpl_display_menu_bridge bridge;
    uint32_t set;
    uint32_t live_custom;
    uint32_t editing_custom;
    bool recording;
    bool menu_ready;
    uint32_t ui_values[3];
    bool post_fires_select;
    unsigned post_calls;
    unsigned publish_calls;
    bool publish_should_fail;
    unsigned read_cfg_calls;
    unsigned write_cfg_calls;
    unsigned relayout_calls;
    bool has_cfg;
    uint32_t cfg_words[FPL_DISPLAY_CFG_WORDS];
    bool write_should_fail;
    bool readback_corrupt;
};

static uint32_t mock_read_set(void *ctx)
{
    return ((struct mock_env *)ctx)->set;
}

static uint32_t mock_read_live_custom(void *ctx)
{
    const struct mock_env *env = ctx;
    return env->live_custom < FPL_DISPLAY_SLOT_CUSTOMS ? env->live_custom : FPL_DISPLAY_SLOT_NONE;
}

static uint32_t mock_read_editing_custom(void *ctx)
{
    const struct mock_env *env = ctx;
    return env->editing_custom < FPL_DISPLAY_SLOT_CUSTOMS ? env->editing_custom : FPL_DISPLAY_SLOT_NONE;
}

static bool mock_is_recording(void *ctx)
{
    return ((struct mock_env *)ctx)->recording;
}

static bool mock_menu_ready(void *ctx)
{
    return ((struct mock_env *)ctx)->menu_ready;
}

static bool mock_read_ui_value(void *ctx, enum fpl_display_menu_control control, uint32_t *value)
{
    const struct mock_env *env = ctx;
    if (control > FPL_DISPLAY_MENU_TAP_ZOOM)
        return false;
    *value = env->ui_values[control];
    return true;
}

static void mock_post_ui_value(void *ctx, enum fpl_display_menu_control control, uint32_t value)
{
    struct mock_env *env = ctx;
    ++env->post_calls;
    env->ui_values[control] = value;
    if (env->post_fires_select)
        assert(fpl_display_slots_on_select(&env->slots, control, value));
}

static bool mock_publish_live(void *ctx, const struct fpl_display_menu_settings *settings)
{
    struct mock_env *env = ctx;
    ++env->publish_calls;
    if (env->publish_should_fail)
        return false;
    return fpl_display_menu_bridge_publish(&env->bridge, settings);
}

static bool mock_read_config(void *ctx, uint32_t words[FPL_DISPLAY_CFG_WORDS])
{
    struct mock_env *env = ctx;
    ++env->read_cfg_calls;
    if (!env->has_cfg)
        return false;
    memcpy(words, env->cfg_words, sizeof env->cfg_words);
    if (env->readback_corrupt)
        words[2] ^= 1u;
    return true;
}

static bool mock_write_config(void *ctx, const uint32_t words[FPL_DISPLAY_CFG_WORDS])
{
    struct mock_env *env = ctx;
    ++env->write_cfg_calls;
    if (env->write_should_fail)
        return false;
    memcpy(env->cfg_words, words, sizeof env->cfg_words);
    env->has_cfg = true;
    return true;
}

static void mock_request_relayout(void *ctx)
{
    ++((struct mock_env *)ctx)->relayout_calls;
}

static void init_env(struct mock_env *env, uint32_t feature_mask)
{
    *env = (struct mock_env){
        .set = 0u,
        .live_custom = 0u,
        .editing_custom = FPL_DISPLAY_SLOT_NONE,
        .menu_ready = true,
        .post_fires_select = true,
    };
    struct fpl_display_menu_settings defaults;
    fpl_display_menu_defaults(&defaults);
    fpl_display_menu_bridge_init(&env->bridge, &defaults);
    const struct fpl_display_slots_ops ops = {
        .context = env,
        .read_set = mock_read_set,
        .read_live_custom = mock_read_live_custom,
        .read_editing_custom = mock_read_editing_custom,
        .is_recording = mock_is_recording,
        .menu_ready = mock_menu_ready,
        .read_ui_value = mock_read_ui_value,
        .post_ui_value = mock_post_ui_value,
        .publish_live = mock_publish_live,
        .read_config = mock_read_config,
        .write_config = mock_write_config,
        .request_relayout = mock_request_relayout,
    };
    fpl_display_slots_init(&env->slots, &ops, feature_mask);
}

static void test_menu_settings_helpers(void)
{
    struct fpl_display_menu_settings s;
    fpl_display_menu_defaults(&s);
    for (uint32_t flip = 0; flip <= 3u; ++flip) {
        assert(fpl_display_menu_select(&s, FPL_DISPLAY_MENU_FLIP, flip));
        uint32_t got = 99u;
        assert(fpl_display_menu_selection_get(&s, FPL_DISPLAY_MENU_FLIP, &got));
        assert(got == flip);
    }
    for (uint32_t d = 0; d <= 3u; ++d) {
        assert(fpl_display_menu_select(&s, FPL_DISPLAY_MENU_DESQUEEZE, d));
        uint32_t got = 99u;
        assert(fpl_display_menu_selection_get(&s, FPL_DISPLAY_MENU_DESQUEEZE, &got));
        assert(got == d);
    }
    for (uint32_t t = 0; t <= 1u; ++t) {
        assert(fpl_display_menu_select(&s, FPL_DISPLAY_MENU_TAP_ZOOM, t));
        uint32_t got = 99u;
        assert(fpl_display_menu_selection_get(&s, FPL_DISPLAY_MENU_TAP_ZOOM, &got));
        assert(got == t);
    }
    uint32_t bad = 0u;
    assert(!fpl_display_menu_selection_get(NULL, FPL_DISPLAY_MENU_FLIP, &bad));
    assert(!fpl_display_menu_selection_get(&s, FPL_DISPLAY_MENU_FLIP, NULL));
    assert(!fpl_display_menu_selection_get(&s, (enum fpl_display_menu_control)9, &bad));

    /* Full settings -> mask only FLIP */
    struct fpl_display_menu_settings m_flip = fpl_display_menu_mask_features(
        &s, 1u << FPL_DISPLAY_MENU_FLIP);
    assert(m_flip.squeeze_milli == 1000u);
    assert(m_flip.flags == 3u);

    /* Mask only DESQUEEZE */
    struct fpl_display_menu_settings m_desq = fpl_display_menu_mask_features(
        &s, 1u << FPL_DISPLAY_MENU_DESQUEEZE);
    assert(m_desq.squeeze_milli == 2000u);
    assert(m_desq.flags == 0u);

    /* Mask only TAP_ZOOM */
    struct fpl_display_menu_settings m_tap = fpl_display_menu_mask_features(
        &s, 1u << FPL_DISPLAY_MENU_TAP_ZOOM);
    assert(m_tap.squeeze_milli == 1000u);
    assert(m_tap.flags == 4u);
}

static void test_bridge_publish_and_read(void)
{
    struct fpl_display_menu_bridge bridge;
    struct fpl_display_menu_settings s;
    fpl_display_menu_defaults(&s);
    fpl_display_menu_bridge_init(&bridge, &s);

    assert(fpl_display_menu_select(&s, FPL_DISPLAY_MENU_FLIP, 1u));
    assert(fpl_display_menu_select(&s, FPL_DISPLAY_MENU_DESQUEEZE, 2u));
    assert(fpl_display_menu_select(&s, FPL_DISPLAY_MENU_TAP_ZOOM, 1u));
    assert(fpl_display_menu_bridge_publish(&bridge, &s));

    uint32_t seq = 0u;
    struct fpl_display_menu_settings out;
    assert(fpl_display_menu_bridge_read(&bridge, 2u, &seq, &out));
    assert(seq == 4u);
    assert(out.squeeze_milli == 1600u);
    assert(out.flags == (2u | 4u));
    assert(fpl_display_menu_bridge_applied(&bridge, seq));
    assert(!fpl_display_menu_bridge_read(&bridge, seq, &seq, &out));

    struct fpl_display_menu_settings invalid = {1234u, 0u};
    assert(!fpl_display_menu_bridge_publish(&bridge, &invalid));
}

static void test_encode_decode(void)
{
    struct fpl_display_menu_settings in[FPL_DISPLAY_SLOT_COUNT];
    for (unsigned i = 0; i < FPL_DISPLAY_SLOT_COUNT; ++i) {
        fpl_display_menu_defaults(&in[i]);
        assert(fpl_display_menu_select(&in[i], FPL_DISPLAY_MENU_FLIP, i % 4u));
        assert(fpl_display_menu_select(&in[i], FPL_DISPLAY_MENU_DESQUEEZE, (i + 1u) % 4u));
        assert(fpl_display_menu_select(&in[i], FPL_DISPLAY_MENU_TAP_ZOOM, i & 1u));
    }
    uint32_t words[FPL_DISPLAY_CFG_WORDS] = {0};
    fpl_display_slots_encode(in, words);
    assert(words[0] == FPL_DISPLAY_CFG_MAGIC);
    assert(words[1] == FPL_DISPLAY_CFG_VERSION);

    struct fpl_display_menu_settings out[FPL_DISPLAY_SLOT_COUNT];
    assert(fpl_display_slots_decode(words, out));
    for (unsigned i = 0; i < FPL_DISPLAY_SLOT_COUNT; ++i) {
        assert(out[i].squeeze_milli == in[i].squeeze_milli);
        assert(out[i].flags == in[i].flags);
    }

    /* Sentinel to verify atomic failure leaves out[] untouched. */
    struct fpl_display_menu_settings untouched[FPL_DISPLAY_SLOT_COUNT];
    memcpy(untouched, out, sizeof untouched);

    uint32_t bad[FPL_DISPLAY_CFG_WORDS];
    memcpy(bad, words, sizeof bad);
    bad[0] ^= 1u;
    assert(!fpl_display_slots_decode(bad, untouched));
    assert(memcmp(untouched, out, sizeof out) == 0);

    memcpy(bad, words, sizeof bad);
    bad[1] = 2u;
    assert(!fpl_display_slots_decode(bad, untouched));

    memcpy(bad, words, sizeof bad);
    bad[4] ^= 0x10u;
    assert(!fpl_display_slots_decode(bad, untouched));

    /* Reserved upper bits 5..7 set in a slot byte with recomputed checksum. */
    memcpy(bad, words, sizeof bad);
    bad[2] |= 0x20u;
    bad[4] = bad[0] ^ bad[1] ^ bad[2] ^ bad[3] ^ 0xFFFFFFFFu;
    assert(!fpl_display_slots_decode(bad, untouched));
    assert(memcmp(untouched, out, sizeof out) == 0);
}

static void test_per_custom_independence_and_switching(void)
{
    struct mock_env env;
    const uint32_t all_features = (1u << FPL_DISPLAY_MENU_FLIP) |
                                  (1u << FPL_DISPLAY_MENU_DESQUEEZE) |
                                  (1u << FPL_DISPLAY_MENU_TAP_ZOOM);
    init_env(&env, all_features);

    /* Startup registration calls select while editing == NONE -> must return true. */
    assert(fpl_display_slots_on_select(&env.slots, FPL_DISPLAY_MENU_FLIP, 2u));
    assert(!env.slots.dirty);

    /* First poll establishes live_key = 0 (STILL 1). */
    fpl_display_slots_poll(&env.slots);
    assert(env.slots.applied_live_key == 0u);
    assert(env.publish_calls == 1u);

    /* Edit STILL Custom 1..4 and CINE Custom 1..4 independently. */
    for (uint32_t s = 0; s < 2u; ++s) {
        env.set = s;
        fpl_display_slots_poll(&env.slots);
        for (uint32_t c = 0; c < 4u; ++c) {
            env.editing_custom = c;
            fpl_display_slots_poll(&env.slots);
            const uint32_t flip_sel = (s * 4u + c) % 4u;
            const uint32_t desq_sel = (3u - c);
            const uint32_t tap_sel = (s ^ c) & 1u;
            assert(fpl_display_slots_on_select(&env.slots, FPL_DISPLAY_MENU_FLIP, flip_sel));
            assert(fpl_display_slots_on_select(&env.slots, FPL_DISPLAY_MENU_DESQUEEZE, desq_sel));
            assert(fpl_display_slots_on_select(&env.slots, FPL_DISPLAY_MENU_TAP_ZOOM, tap_sel));
            fpl_display_slots_poll(&env.slots);
        }
        env.editing_custom = FPL_DISPLAY_SLOT_NONE;
        fpl_display_slots_poll(&env.slots);
    }

    /* Verify switching live custom & STILL/CINE publishes each slot independently. */
    uint32_t seq = 2u;
    struct fpl_display_menu_settings got;
    while (fpl_display_menu_bridge_read(&env.bridge, seq, &seq, &got)) {}

    for (uint32_t s = 0; s < 2u; ++s) {
        for (uint32_t c = 0; c < 4u; ++c) {
            env.set = s;
            env.live_custom = c;
            fpl_display_slots_poll(&env.slots);
            assert(env.slots.applied_live_key == s * 4u + c);
            if (fpl_display_menu_bridge_read(&env.bridge, seq, &seq, &got)) {}
            uint32_t flip_got = 99u, desq_got = 99u, tap_got = 99u;
            assert(fpl_display_menu_selection_get(&got, FPL_DISPLAY_MENU_FLIP, &flip_got));
            assert(fpl_display_menu_selection_get(&got, FPL_DISPLAY_MENU_DESQUEEZE, &desq_got));
            assert(fpl_display_menu_selection_get(&got, FPL_DISPLAY_MENU_TAP_ZOOM, &tap_got));
            assert(flip_got == (s * 4u + c) % 4u);
            assert(desq_got == (3u - c));
            assert(tap_got == ((s ^ c) & 1u));
        }
    }

    /* Editing an inactive custom (STILL 2) does not clobber active STILL 1. */
    env.set = 0u;
    env.live_custom = 0u; /* STILL 1 */
    fpl_display_slots_poll(&env.slots);
    while (fpl_display_menu_bridge_read(&env.bridge, seq, &seq, &got)) {}

    env.editing_custom = 1u; /* STILL 2 */
    fpl_display_slots_poll(&env.slots);
    const unsigned publishes_before = env.publish_calls;
    assert(fpl_display_slots_on_select(&env.slots, FPL_DISPLAY_MENU_FLIP, 3u));
    fpl_display_slots_poll(&env.slots);
    assert(env.publish_calls == publishes_before);
    assert(!fpl_display_menu_bridge_read(&env.bridge, seq, &seq, &got));
    uint32_t slot1_flip = 99u, slot0_flip = 99u;
    assert(fpl_display_menu_selection_get(&env.slots.slots[1], FPL_DISPLAY_MENU_FLIP, &slot1_flip));
    assert(fpl_display_menu_selection_get(&env.slots.slots[0], FPL_DISPLAY_MENU_FLIP, &slot0_flip));
    assert(slot1_flip == 3u);
    assert(slot0_flip == 0u);
}

static void test_unset_editor_saves_to_active_custom(void)
{
    assert(fpl_display_editing_custom(0u, 1u) == 1u);
    assert(fpl_display_editing_custom(0u, FPL_DISPLAY_SLOT_NONE) == 0u);
    assert(fpl_display_editing_custom(2u, 1u) == 2u);
    assert(fpl_display_editing_custom(4u, 1u) == FPL_DISPLAY_SLOT_NONE);
    assert(fpl_display_editing_custom(FPL_EDITING_CUSTOM_UNSET, FPL_DISPLAY_SLOT_NONE) == FPL_DISPLAY_SLOT_NONE);

    struct mock_env env;
    init_env(&env, 1u << FPL_DISPLAY_MENU_DESQUEEZE);
    env.live_custom = 1u;
    env.editing_custom = fpl_display_editing_custom(FPL_EDITING_CUSTOM_UNSET, env.live_custom);
    fpl_display_slots_poll(&env.slots);
    assert(fpl_display_slots_on_select(&env.slots, FPL_DISPLAY_MENU_DESQUEEZE, 1u));
    fpl_display_slots_poll(&env.slots);
    assert(env.slots.slots[0].squeeze_milli == 1000u);
    assert(env.slots.slots[1].squeeze_milli == 1333u);
    assert(env.slots.slots[FPL_DISPLAY_SLOT_CUSTOMS + 1u].squeeze_milli == 1000u);

    env.editing_custom = FPL_DISPLAY_SLOT_NONE;
    for (unsigned i = 0; i < FPL_DISPLAY_SAVE_STABLE_TICKS; ++i)
        fpl_display_slots_poll(&env.slots);
    assert(env.write_cfg_calls == 1u);
    struct mock_env restarted;
    init_env(&restarted, 1u << FPL_DISPLAY_MENU_DESQUEEZE);
    memcpy(restarted.cfg_words, env.cfg_words, sizeof restarted.cfg_words);
    restarted.has_cfg = true;
    assert(fpl_display_slots_load(&restarted.slots));
    assert(restarted.slots.slots[0].squeeze_milli == 1000u);
    assert(restarted.slots.slots[1].squeeze_milli == 1333u);
}

static void test_push_echo_and_lcd_off(void)
{
    struct mock_env env;
    init_env(&env, 1u << FPL_DISPLAY_MENU_FLIP);

    /* Store 180 (1) in STILL 1, Mirror (2) in STILL 2. */
    env.editing_custom = 0u;
    fpl_display_slots_poll(&env.slots);
    assert(fpl_display_slots_on_select(&env.slots, FPL_DISPLAY_MENU_FLIP, 1u));
    fpl_display_slots_poll(&env.slots);

    env.editing_custom = 1u;
    fpl_display_slots_poll(&env.slots);
    assert(fpl_display_slots_on_select(&env.slots, FPL_DISPLAY_MENU_FLIP, 2u));
    fpl_display_slots_poll(&env.slots);

    /* Wait 40 ticks so STILL 1=1, STILL 2=2 are persisted and dirty=false. */
    env.editing_custom = FPL_DISPLAY_SLOT_NONE;
    for (unsigned i = 0; i < FPL_DISPLAY_SAVE_STABLE_TICKS; ++i)
        fpl_display_slots_poll(&env.slots);
    assert(!env.slots.dirty);
    assert(env.write_cfg_calls == 1u);

    /* Switching into STILL 1 triggers POST_INT(1) -> echo must NOT mark dirty. */
    env.ui_values[FPL_DISPLAY_MENU_FLIP] = 2u;
    env.post_calls = 0u;
    env.post_fires_select = true;
    env.editing_custom = 0u;
    fpl_display_slots_poll(&env.slots);
    assert(env.post_calls == 1u);
    assert(env.ui_values[FPL_DISPLAY_MENU_FLIP] == 1u);
    fpl_display_slots_poll(&env.slots);
    assert(!env.slots.dirty);

    /* Even if POST_INT doesn't fire callback immediately, subsequent user edit works. */
    env.editing_custom = FPL_DISPLAY_SLOT_NONE;
    fpl_display_slots_poll(&env.slots);
    env.post_fires_select = false;
    env.ui_values[FPL_DISPLAY_MENU_FLIP] = 0u;
    env.editing_custom = 0u;
    fpl_display_slots_poll(&env.slots);
    assert(env.post_calls == 2u);
    /* User edits STILL 1 to 3 (180+Mirror) instead of 1. */
    assert(fpl_display_slots_on_select(&env.slots, FPL_DISPLAY_MENU_FLIP, 3u));
    fpl_display_slots_poll(&env.slots);
    assert(env.slots.dirty);
    uint32_t flip0 = 0u;
    assert(fpl_display_menu_selection_get(&env.slots.slots[0], FPL_DISPLAY_MENU_FLIP, &flip0));
    assert(flip0 == 3u);

    /* LCD-off mode (live_custom = 4) must not call publish_live or lose applied_live_key. */
    const unsigned pub_before = env.publish_calls;
    env.live_custom = 4u;
    fpl_display_slots_poll(&env.slots);
    assert(env.publish_calls == pub_before);
    assert(env.slots.applied_live_key == 0u);
    /* Returning to STILL 2 publishes slot 1. */
    env.live_custom = 1u;
    fpl_display_slots_poll(&env.slots);
    assert(env.publish_calls == pub_before + 1u);
    assert(env.slots.applied_live_key == 1u);
}

static void test_persistence_debounce_revert_recording_retry_and_reload(void)
{
    struct mock_env env;
    init_env(&env, 1u << FPL_DISPLAY_MENU_FLIP);

    fpl_display_slots_poll(&env.slots);
    env.editing_custom = 0u;
    fpl_display_slots_poll(&env.slots);

    /* Edit to 1, then revert to 0 before 40 ticks -> no write. */
    assert(fpl_display_slots_on_select(&env.slots, FPL_DISPLAY_MENU_FLIP, 1u));
    for (unsigned i = 0; i < 10u; ++i)
        fpl_display_slots_poll(&env.slots);
    assert(env.slots.dirty);
    assert(fpl_display_slots_on_select(&env.slots, FPL_DISPLAY_MENU_FLIP, 0u));
    fpl_display_slots_poll(&env.slots);
    assert(!env.slots.dirty);
    for (unsigned i = 0; i < 50u; ++i)
        fpl_display_slots_poll(&env.slots);
    assert(env.write_cfg_calls == 0u);

    /* Edit to 2, defer while recording for 60 ticks -> no write. */
    assert(fpl_display_slots_on_select(&env.slots, FPL_DISPLAY_MENU_FLIP, 2u));
    env.recording = true;
    for (unsigned i = 0; i < 60u; ++i)
        fpl_display_slots_poll(&env.slots);
    assert(env.write_cfg_calls == 0u);

    /* Stop recording: 39 ticks no write, 40th tick writes. */
    env.recording = false;
    for (unsigned i = 0; i < FPL_DISPLAY_SAVE_STABLE_TICKS - 1u; ++i)
        fpl_display_slots_poll(&env.slots);
    assert(env.write_cfg_calls == 0u);
    fpl_display_slots_poll(&env.slots);
    assert(env.write_cfg_calls == 1u);
    assert(!env.slots.dirty);

    /* Readback corruption / write failure retries up to FPL_DISPLAY_SAVE_MAX_FAILURES. */
    env.readback_corrupt = true;
    assert(fpl_display_slots_on_select(&env.slots, FPL_DISPLAY_MENU_FLIP, 1u));
    for (unsigned attempt = 0; attempt < FPL_DISPLAY_SAVE_MAX_FAILURES + 2u; ++attempt) {
        for (unsigned i = 0; i < FPL_DISPLAY_SAVE_STABLE_TICKS; ++i)
            fpl_display_slots_poll(&env.slots);
    }
    assert(env.write_cfg_calls == 1u + FPL_DISPLAY_SAVE_MAX_FAILURES);
    assert(env.slots.save_failures == FPL_DISPLAY_SAVE_MAX_FAILURES);
    assert(env.slots.dirty);

    /* A subsequent edit resets save_failures and succeeds once readback is healthy. */
    env.readback_corrupt = false;
    assert(fpl_display_slots_on_select(&env.slots, FPL_DISPLAY_MENU_FLIP, 3u));
    fpl_display_slots_poll(&env.slots);
    assert(env.slots.save_failures == 0u);
    for (unsigned i = 0; i < FPL_DISPLAY_SAVE_STABLE_TICKS; ++i)
        fpl_display_slots_poll(&env.slots);
    assert(!env.slots.dirty);
    assert(env.write_cfg_calls == 2u + FPL_DISPLAY_SAVE_MAX_FAILURES);

    /* Cold boot reload into fresh state restores persisted table and publishes immediately. */
    struct mock_env cold;
    init_env(&cold, 1u << FPL_DISPLAY_MENU_FLIP);
    memcpy(cold.cfg_words, env.cfg_words, sizeof cold.cfg_words);
    cold.has_cfg = true;
    cold.live_custom = 0u;
    assert(fpl_display_slots_load(&cold.slots));
    assert(!cold.slots.dirty);

    fpl_display_slots_poll(&cold.slots);
    uint32_t seq = 2u;
    struct fpl_display_menu_settings got;
    assert(fpl_display_menu_bridge_read(&cold.bridge, seq, &seq, &got));
    uint32_t flip_got = 99u;
    assert(fpl_display_menu_selection_get(&got, FPL_DISPLAY_MENU_FLIP, &flip_got));
    assert(flip_got == 3u);
}

static void test_relayout_transitions(void)
{
    struct mock_env env;
    init_env(&env, 1u << FPL_DISPLAY_MENU_FLIP);

    /* Configure STILL 1 = Off (0), STILL 2 = 180 (1), STILL 3 = Mirror (2). */
    env.editing_custom = 1u;
    fpl_display_slots_poll(&env.slots);
    assert(fpl_display_slots_on_select(&env.slots, FPL_DISPLAY_MENU_FLIP, 1u));
    env.editing_custom = 2u;
    fpl_display_slots_poll(&env.slots);
    assert(fpl_display_slots_on_select(&env.slots, FPL_DISPLAY_MENU_FLIP, 2u));
    env.editing_custom = FPL_DISPLAY_SLOT_NONE;
    fpl_display_slots_poll(&env.slots);

    /* Initial live publish (STILL 1 = Off, default) skips relayout. */
    assert(env.relayout_calls == 0u);
    assert(!env.slots.relayout_followup);

    /* Off -> 180: 1 relayout, no follow-up. */
    env.live_custom = 1u;
    fpl_display_slots_poll(&env.slots);
    assert(env.relayout_calls == 1u);
    assert(!env.slots.relayout_followup);

    /* 180 -> Mirror (two different non-zero modes): 1 immediate + 1 follow-up on next poll. */
    env.live_custom = 2u;
    fpl_display_slots_poll(&env.slots);
    assert(env.relayout_calls == 2u);
    assert(env.slots.relayout_followup);
    fpl_display_slots_poll(&env.slots);
    assert(env.relayout_calls == 3u);
    assert(!env.slots.relayout_followup);

    /* Mirror -> Off: 1 relayout, no follow-up. */
    env.live_custom = 0u;
    fpl_display_slots_poll(&env.slots);
    assert(env.relayout_calls == 4u);
    assert(!env.slots.relayout_followup);

    /* LCD-off (4) -> no relayout. */
    env.live_custom = 4u;
    fpl_display_slots_poll(&env.slots);
    assert(env.relayout_calls == 4u);

    /* Cold-boot non-default slot triggers initial relayout on first publish. */
    struct mock_env cold;
    init_env(&cold, 1u << FPL_DISPLAY_MENU_FLIP);
    assert(fpl_display_menu_select(&cold.slots.slots[0], FPL_DISPLAY_MENU_FLIP, 1u));
    fpl_display_slots_poll(&cold.slots);
    assert(cold.relayout_calls == 1u);
    assert(!cold.slots.relayout_followup);
}

int main(void)
{
    test_menu_settings_helpers();
    test_bridge_publish_and_read();
    test_encode_decode();
    test_per_custom_independence_and_switching();
    test_unset_editor_saves_to_active_custom();
    test_push_echo_and_lcd_off();
    test_persistence_debounce_revert_recording_retry_and_reload();
    test_relayout_transitions();
    printf("All display_slots tests passed.\n");
    return 0;
}
