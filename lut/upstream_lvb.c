#include "upstream_colshare.h"

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;

#define LVB_REC 24u
#define LVB_OFF 36u
#define LVB_OFF_BASE 82u
#define LVB_Q9 512u
#define LVB_CURVES 0xc09a6d44u

#define USED __attribute__((used))
#define FW(address, type) ((type)(uintptr_t)(address))

struct lut4_state {
    struct { u32 jft_why[1], ready, ygam_posts; } lvb;
    const struct lvb_set *volatile set;
    struct lvb_mem *memory;
    const struct sl_svc *svc;
};

static struct lut4_state ygam_state = { .lvb.ready = 1 };

static struct lut4_state *color_ctx(void)
{
    return &ygam_state;
}

/* Generated from the pinned fpSup implementation and verified fp L catalogue. */
#include "upstream_lvb_port.h"

static void copy(void *destination, const void *source, u32 bytes)
{
    u8 *out = destination;
    const u8 *in = source;
    for (u32 i = 0; i < bytes; ++i)
        out[i] = in[i];
}

static u32 lvb_rd(u32 address);

static const struct lvb_set *lvb_cur(struct lut4_state *state)
{
    const struct lvb_set *set = state->set;
    return set && lvb_rd(LVB_P08) == (u32)(uintptr_t)set->mat08 ? set : 0;
}

static struct lvb_mem *lvb_mem(struct lut4_state *state)
{
    return state->memory;
}

static int library_same(const void *a, const void *b, u32 bytes)
{
    const u8 *left = a;
    const u8 *right = b;
    for (u32 i = 0; i < bytes; ++i)
        if (left[i] != right[i])
            return 0;
    return 1;
}

#include "upstream_lvb_functions.h"

bool fpl_upstream_lvb_knee_matches(const struct lvb_mem *memory)
{
    if (!memory || memory->kn.buf > 1 ||
        (memory->kn.magic && memory->kn.magic != LVB_KN_MAGIC))
        return false;
    const bool held = memory->kn.on || memory->kn.pend;
    for (u32 i = 0; i < 3; ++i) {
        const u32 pointer = held ? (u32)(uintptr_t)memory->kn.rec[memory->kn.buf] : lvb_kstock(i);
        const u32 control = (memory->kn.on ? 1u : 0u) | (held && i ? 0x100u : 0u);
        if (lvb_rd(lvb_kptr(i)) != pointer || lvb_rd(lvb_kptr(i) + 4u) != 1 ||
            lvb_rd(lvb_kdesc(i)) != control)
            return false;
    }
    return true;
}

int fpl_upstream_lvb_knee_step(struct lvb_mem *memory, const struct lvb_set *set,
                              const struct sl_svc *service)
{
    if (!service || !service->publish || !fpl_upstream_lvb_knee_matches(memory))
        return -1;
    memory->kn.magic = LVB_KN_MAGIC;
    memory->kn.claimed = 1;
    struct lut4_state state = { .set = set, .memory = memory, .svc = service };
    lvb_knee(&state);
    return !memory->kn.on && !memory->kn.pend;
}

extern const u8 lvb_ygam_stub[];
extern volatile u32 lvb_ygam_words[2];

uintptr_t fpl_upstream_lvb_ygam_entry(uintptr_t stock_thumb)
{
    if (!(stock_thumb & 1u))
        return 0;
    lvb_ygam_words[0] = stock_thumb;
    lvb_ygam_words[1] = (uintptr_t)&lvb_ygam_post;
    return (uintptr_t)lvb_ygam_stub | 1u;
}

void fpl_upstream_lvb_ygam_set(const struct lvb_set *set)
{
    ygam_state.set = set;
}

bool fpl_upstream_lvb_validate(const uint8_t *jft, uint32_t bytes)
{
    if (!jft || bytes != JFT_BYTES || lvb_u32(jft) != JFT_MAGIC ||
        lvb_u32(jft + 4u) != 1u || lvb_u32(jft + 8u) != 64u ||
        lvb_u32(jft + 12u) != JFT_BYTES || lvb_u32(jft + 40u) != JFT_JFIT)
        return false;
    const uint8_t *payload = jft + 64u;
    if (lvb_u32(payload) || lvb_fnv(payload, bytes - 64u) != lvb_u32(jft + 56u))
        return false;
    for (unsigned i = 0; i < 9; ++i) {
        const int32_t first = lvb_s16(payload + 4u + 2u * i);
        const int32_t second = lvb_s16(payload + JFT_PAY_M1 + 2u * i);
        if (first < -1024 || first > 1023 || second < -1024 || second > 1023)
            return false;
    }
    for (unsigned i = 0; i < 3u * LVB_N; ++i)
        if (lvb_u16(payload + 24u + 2u * i) > 8190u)
            return false;
    const uint8_t *hue = payload + 24u + 6u * LVB_N + 16u + 96u;
    uint32_t ring = 0;
    for (unsigned i = 0; i < 24; ++i) {
        const uint32_t next = lvb_u16(hue + 2u * ((i + 1u) % 24u));
        const uint32_t step = (next - lvb_u16(hue + 2u * i)) & 0xffffu;
        if (step < 683u)
            return false;
        ring += step;
    }
    if (ring != 65536u)
        return false;
    const uint8_t *knee = payload + JFT_PAY_KN;
    const uint32_t enabled = lvb_u32(knee);
    if (enabled > 1u)
        return false;
    if (enabled) {
        for (unsigned i = 0; i < 2; ++i) {
            const uint8_t *pair = knee + 4u + 6u * i;
            if (lvb_u16(pair) > 511u || lvb_u16(pair + 2u) > 511u ||
                pair[4] > 24u || pair[5] > 24u)
                return false;
        }
    }
    return true;
}

int fpl_upstream_lvb_build(struct lvb_mem *memory, struct lvb_set *set,
                           const uint8_t *jft, uint32_t bytes, const struct lib_entry *entry)
{
    if (!memory || !set || !jft || !entry || bytes != JFT_BYTES ||
        ((uintptr_t)set & 63u) || lvb_u32(jft + 64u))
        return -1;
    struct lut4_state state;
    if (!lvb_jft_in(&state, memory, set, entry, jft))
        return -2;
    set->crec.n = 0;
    return lvb_build(memory, set);
}
