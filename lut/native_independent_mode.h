/* fp L 3.02 dedicated ISP key. Included after the stock LUT set helpers. */
#define LVB_PRIVATE_KEY 0x28u
#define IND_RGB2_ALT 0xc0b70008u
#define IND_RGB1_ALT 0xc0b70368u
#define IND_YCM_ALT  0xc2f29c0cu
#define IND_BLEND    0xc0b73508u

static u32 lvb_u32(const u8 *p);

/* Move the fitted row to the extra slot and restore the original row. */
static int independent_move_row(u8 *rows, u32 stock, u32 n, u32 stride, u32 source_key) {
    const u8 *original = (const void *)(uintptr_t)stock;
    for (u32 i = 0; i < n; i++) {
        if (lvb_u32(original + i * stride) != source_key) continue;
        u8 *src = rows + i * stride;
        u8 *entry = rows + n * stride;
        copy(entry, src, stride);
        *(u32 *)entry = LVB_PRIVATE_KEY;
        copy(src, original + i * stride, stride);
        return 1;
    }
    return 0;
}

static void independent_alt(u8 *rows, u32 stock, u32 n, u32 stride, const void *entry) {
    copy(rows, (const void *)(uintptr_t)stock, n * stride);
    copy(rows + n * stride, entry, stride);
}

static int independent_record(struct lvb_mem *M, struct lvb_set *S) {
    if (!S->jft) {
        copy(S->ycm, (const void *)(uintptr_t)LVB_T28, LVB_N28 * LVB_R28);
        copy(S->ceq, (const void *)(uintptr_t)LVB_T50, LVB_N50 * LVB_R50);
    }
    const u32 base = S->jft ? LVB_DONOR : LVB_OFF;
    copy(S->blend, (const void *)(uintptr_t)IND_BLEND, 14u * 8u);
    if (!independent_move_row(S->mat08, LVB_T08, LVB_N08, LVB_REC, LVB_DONOR) ||
        !independent_move_row(S->mat10, LVB_T10, LVB_N10, LVB_REC, LVB_DONOR) ||
        !independent_move_row((u8 *)S->modes, LVB_T70, LVB_N70, 8u, LVB_DONOR) ||
        !independent_move_row(S->ycm, LVB_T28, LVB_N28, LVB_R28, base) ||
        !independent_move_row(S->ceq, LVB_T50, LVB_N50, LVB_R50, base) ||
        !independent_move_row((u8 *)S->blend, IND_BLEND, 14u, 8u, LVB_DONOR))
        return 5;
    independent_alt(S->alternate08, IND_RGB2_ALT, 36u, LVB_REC, S->mat08 + LVB_N08 * LVB_REC);
    independent_alt(S->alternate10, IND_RGB1_ALT, 34u, LVB_REC, S->mat10 + LVB_N10 * LVB_REC);
    independent_alt(S->alternate_ycm, IND_YCM_ALT, 35u, LVB_R28, S->ycm + LVB_N28 * LVB_R28);
    M->list48[LVB_N48] = LVB_PRIVATE_KEY;

    struct cols_rec *r = &S->crec;
    r->n = 0;
    const u32 offsets[] = {0x10, 0x18, 0x20, 0x28, 0x30, 0x48, 0x50, 0x70, 0x88, 0x08};
    const u32 counts[] = {LVB_N10 + 1u, 37u, 35u, LVB_N28 + 1u, 36u,
                          LVB_N48 + 1u, LVB_N50 + 1u, LVB_N70 + 1u, 15u, LVB_N08 + 1u};
    const void *tables[] = {S->mat10, S->alternate08, S->alternate10, S->ycm,
                            S->alternate_ycm, M->list48, S->ceq, S->modes, S->blend, S->mat08};
    for (u32 i = 0; i < sizeof offsets / sizeof offsets[0]; i++) {
        r->w[r->n].off = offsets[i]; r->w[r->n]._r = 0;
        r->w[r->n++].val = (u32)(uintptr_t)tables[i];
        r->w[r->n].off = offsets[i] + 4u; r->w[r->n]._r = 0;
        r->w[r->n++].val = counts[i];
    }
    return 0;
}

static int independent_publish(struct lut4_state *s, struct lvb_mem *M, struct lvb_set *next, u32 key) {
    const struct cols_api *api = s->cols.api;
    adj_prepare_display(s, key, (u32)(uintptr_t)next->mat08);
    M->publishing = next;
    if (api->set_record(api, API_ID, key, &next->crec) == SL_OK) {
        if (lvb_rd(LVB_P08) == (u32)(uintptr_t)next->mat08)
            return 1;
        /* The cursor moved away. The API registered a reference that this
         * caller may now free, so retire it while the old root still holds. */
        api->set_record(api, API_ID, key, 0);
    }
    s->adjustments_next_matrix = 0;
    M->publishing = 0;
    return 0;
}

static void independent_finish(struct lut4_state *s, struct lvb_mem *M) {
    if (!M->publishing) return;
    u32 shown = adj_shown_key(s);
    adj_follow_display(s, shown);
    __asm__ volatile("dmb ish" ::: "memory");
    s->adjustments_next_matrix = 0;
    M->publishing = 0;
}

/* The RGB2 count is published last by COL-Share and restored first.
 * The shared key reader handles matrix, chroma, CEQ and metadata paths.
 * The tone-request producer loads its own key directly and has a separate
 * entry. Its special request flag must keep the original key. */
__asm__(
"   .arm\n"
"   .macro independent_choose\n"
"   cmp r0, #0\n"
"   bne .Lind_done\\@\n"
"   movw ip, #0x8ecc\n"
"   movt ip, #0xc2f2\n"
"   ldr r2, [ip, #12]\n"
"   cmp r2, #36\n"
"   bne .Lind_done\\@\n"
"   ldr r2, [ip, #8]\n"
"   movw ip, #0xf990\n"
"   movt ip, #0xc0b6\n"
"   cmp r2, ip\n"
"   movne r0, #0x28\n"
".Lind_done\\@:\n"
"   .endm\n"
"independent_rgb_key:\n"
"   push {r2, r3, ip, lr}\n"
"   mrs r3, cpsr\n"
"   ldr r0, [r0, #0x30]\n"
"   independent_choose\n"
"   msr apsr_nzcvq, r3\n"
"   pop {r2, r3, ip, pc}\n"
"independent_tone_key:\n"
"   push {r0-r3, ip, lr}\n"
"   mrs r3, cpsr\n"
"   ldr r0, [r1, #0x30]\n"
"   ldrb ip, [r2, #0xe0]\n"
"   cmp ip, #0\n"
"   bne 1f\n"
"   independent_choose\n"
"1:\n"
"   mov fp, r0\n"
"   msr apsr_nzcvq, r3\n"
"   pop {r0-r3, ip, pc}\n"
"   .purgem independent_choose\n"
"   .thumb\n");
extern const u8 independent_rgb_key[], independent_tone_key[];

static int independent_install(const struct sl_svc *svc) {
    const u32 sites[] = {0xc02d1244u, 0xc02d4a5cu};
    const u32 stock[] = {0x05900030u, 0xe591b030u};
    for (u32 i = 0; i < 2u; i++)
        if (lvb_rd(sites[i]) != stock[i] || svc->claim(svc, sites[i], 4u, &stock[i], SL_EXCL) != SL_OK)
            return 0;
    u32 v = svc->cave_alloc(svc, 16u);
    if (!v || (v & 7u)) return 0;
    const u32 destinations[] = {(u32)(uintptr_t)independent_rgb_key, (u32)(uintptr_t)independent_tone_key};
    for (u32 i = 0; i < 2u; i++) {
        lvb_wr(v + 8u * i, 0xe51ff004u);
        lvb_wr(v + 8u * i + 4u, destinations[i] & ~1u);
    }
    svc->publish(svc);
    lvb_wr(sites[0], (cl_bl(sites[0], v) & 0xffffffu) | 0x0a000000u);
    lvb_wr(sites[1], cl_bl(sites[1], v + 8u));
    svc->publish(svc);
    return 1;
}
