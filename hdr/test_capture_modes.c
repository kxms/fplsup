#include "capture_modes.h"

#include <assert.h>
#include <stdio.h>

enum { FACTORY_ROWS = 5, JPEG_FINE = 2, DNG_JPEG = 0 };

struct fake_menu {
    uint32_t factory;
    uint32_t visible_row;
    uint32_t writes;
    bool editable;
    bool fail_announce_once;
    bool ignore_next_write;
    uint32_t capture_factory;
    bool capture_available;
};

static bool editable(void *context)
{
    return ((struct fake_menu *)context)->editable;
}

static int get_factory(void *context, uint32_t *value)
{
    *value = ((struct fake_menu *)context)->factory;
    return 0;
}

static int set_factory(void *context, uint32_t value)
{
    struct fake_menu *menu = context;
    ++menu->writes;
    if (menu->ignore_next_write) {
        menu->ignore_next_write = false;
        return 0;
    }
    menu->factory = value;
    return 0;
}

static int publish(void *context, uint32_t row)
{
    struct fake_menu *menu = context;
    if (menu->fail_announce_once) {
        menu->fail_announce_once = false;
        return -1;
    }
    menu->visible_row = row;
    return 0;
}

static bool read_capture(void *context, uint32_t *value)
{
    struct fake_menu *fake = context;
    if (!fake->capture_available)
        return false;
    *value = fake->capture_factory;
    return true;
}

int main(void)
{
    struct fake_menu fake = {.editable = true, .factory = DNG_JPEG};
    const struct fpl_hdr_quality_ops ops = {&fake, editable, get_factory, set_factory, publish};
    struct fpl_hdr_quality menu;
    const struct fpl_hdr_quality_source source = {&menu, &fake, read_capture};
    assert(fpl_hdr_quality_init(&menu, &ops, FACTORY_ROWS, JPEG_FINE, DNG_JPEG) == 0);

    /* Enter single HDR from DNG+JPEG. Its factory plan must now be JPEG-only. */
    assert(fpl_hdr_quality_select(&menu, FACTORY_ROWS + 1) == 0);
    assert(fake.factory == JPEG_FINE);
    assert(fpl_hdr_quality_for_shot(NULL) == FPL_HDR_CAPTURE_STOCK);
    assert(fpl_hdr_quality_for_shot(&source) == FPL_HDR_CAPTURE_STOCK);
    fake.capture_available = true;
    fake.capture_factory = DNG_JPEG;
    assert(fpl_hdr_quality_for_shot(&source) == FPL_HDR_CAPTURE_STOCK);
    fake.capture_factory = JPEG_FINE;
    enum fpl_hdr_capture_mode shot = fpl_hdr_quality_for_shot(&source);
    assert(shot == FPL_HDR_CAPTURE_JPEG);

    /* Selecting native Fine from HDR shares the factory value but disables HDR. */
    assert(fpl_hdr_quality_select(&menu, JPEG_FINE) == 0);
    assert(fake.writes == 1);
    assert(fpl_hdr_quality_capture(&menu, fake.factory) == FPL_HDR_CAPTURE_STOCK);
    assert(shot == FPL_HDR_CAPTURE_JPEG);

    assert(fpl_hdr_quality_select(&menu, FACTORY_ROWS) == 0);
    assert(fake.factory == DNG_JPEG);
    assert(fpl_hdr_quality_capture(&menu, fake.factory) == FPL_HDR_CAPTURE_WITH_DNG);
    assert(fpl_hdr_quality_for_shot(&source) == FPL_HDR_CAPTURE_STOCK);
    fake.capture_factory = DNG_JPEG;
    assert(fpl_hdr_quality_for_shot(&source) == FPL_HDR_CAPTURE_WITH_DNG);
    assert(fpl_hdr_quality_capture(&menu, JPEG_FINE) == FPL_HDR_CAPTURE_STOCK);
    assert(fpl_hdr_quality_select(&menu, DNG_JPEG) == 0);
    assert(fpl_hdr_quality_capture(&menu, fake.factory) == FPL_HDR_CAPTURE_STOCK);

    /* Reject a selection when the factory has not applied it. */
    fake.ignore_next_write = true;
    assert(fpl_hdr_quality_select(&menu, FACTORY_ROWS + 1) != 0);
    assert(fake.factory == DNG_JPEG && fake.visible_row == DNG_JPEG);
    assert(fpl_hdr_quality_capture(&menu, fake.factory) == FPL_HDR_CAPTURE_STOCK);

    assert(fpl_hdr_quality_select(&menu, FACTORY_ROWS) == 0);
    fake.fail_announce_once = true;
    assert(fpl_hdr_quality_select(&menu, FACTORY_ROWS + 1) != 0);
    assert(fake.factory == DNG_JPEG && fake.visible_row == FACTORY_ROWS);
    assert(fpl_hdr_quality_capture(&menu, fake.factory) == FPL_HDR_CAPTURE_WITH_DNG);

    fake.factory = JPEG_FINE;
    assert(fpl_hdr_quality_sync(&menu) == 0);
    assert(fake.visible_row == JPEG_FINE);
    assert(fpl_hdr_quality_capture(&menu, fake.factory) == FPL_HDR_CAPTURE_STOCK);
    fake.editable = false;
    assert(fpl_hdr_quality_select(&menu, FACTORY_ROWS) != 0);
    assert(fake.factory == JPEG_FINE);
    puts("HDR quality selection, file plans, and rollback passed");
    return 0;
}
