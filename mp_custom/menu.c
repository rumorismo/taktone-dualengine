/* SPDX-License-Identifier: GPL-2.0-or-later */
/* 3-tab Machine Select menu (FUNC+SYN1 / FUNC+SRC):
 *   LEFT   (tab 0): < CPU2 >  — CPU 2 synth machines (DIGISLICER belongs to SRC)
 *   CENTER (tab 1): < SRC >   — Stock Digitakt sampler machines (0..3)
 *   RIGHT  (tab 2): < FLTR >  — MULTI-MODE filter
 * Opens directly on < CPU2 > if the current track already runs a CPU 2 synth,
 * on < SRC > for stock sampler tracks (press LEFT for CPU 2 synths, RIGHT for FLTR),
 * or on < FLTR > when opened from the FLTR page. */
#include <stdint.h>
#include "digitakt-mk1/core3.h"

#define KEY_YES   12
#define KEY_NO    13
#define KEY_LEFT  16
#define KEY_RIGHT 17
#define FILTER_STOCK 0x100

#define TAB_CPU2  0
#define TAB_SRC   1
#define TAB_FLTR  2

static int sample_machine(uint32_t id)
{
    return id < 4u || id == 5u; /* Stock samplers and DIGISLICER */
}

#define PAGE_FILTER 2
#define P_APP     164
#define S_VIEW    420
#define V_LIST    76
#define V_CURRENT 416
#define V_MACHINE 436
#define V_STEP    480
#define E_KEY     12
#define E_FLAGS   16
#define E_TAPPED  0x10
#define FIELD(p, off) (*(uint32_t *)((char *)(p) + (off)))

struct fn { void *data, *pad, *manager, *invoker; };
struct vec { int32_t *begin, *end, *cap; };

extern uint32_t MENU_NEW(uint32_t);
extern void MENU_ITEM(void *, struct fn *, struct fn *, struct fn *, struct fn *, int32_t, int32_t);
extern void MENU_FN_FREE(struct fn *);
extern void MENU_ADD(void *, void *);
extern void MENU_CLEAR(void *);
extern void MENU_CURSOR(void *, int32_t, int32_t);
extern void MENU_VEC_FREE(void *);
extern uint32_t MENU_KEY_FN(void *, void *);
extern void MENU_CLOSE(void *, int32_t);
extern void MENU_PAGE_STEP(void *, int32_t, int32_t);
extern void MENU_SHOW(void *);
extern int32_t MENU_PAGE_FN(void *, int32_t);
extern uint32_t MENU_NAME_FN(int32_t);
extern void MENU_HLINE(void *, int32_t, int32_t, int32_t, int32_t);
extern void MENU_TEXT(void *, void *, int32_t, int32_t, int32_t, const char *);
extern char MENU_WAVE[], MENU_FONT[];
extern char MENU_NAME_MGR[], MENU_NAME_CALL[], MENU_ICON_MGR[], MENU_ICON_CALL[];
extern uint32_t APP_FN(void);
extern uint32_t APP_TRACKS(void *);
extern int32_t SRC_TRACK_FN(void *);
extern void SRC_DIRTY_FN(void *);
extern void mp_menu_list(struct vec *, int32_t);
extern void mp_menu_no_step(void);

uint32_t mp_menu_filter;                                 /* 1 only on TAB_FLTR (read by menu.s) */
static uint32_t mp_menu_tab = TAB_SRC;                   /* 0=CPU2, 1=SRC, 2=FLTR */
static uint32_t stock_step;
static uint32_t from_filter_page;
static void *page_owner;
void *mp_menu_back;

static struct fn view_fn(void *view, char *manager, char *invoker)
{
    void **closure = (void **)MENU_NEW(4);
    *closure = view;
    return (struct fn){closure, 0, manager, invoker};
}

static void add_row(void *view, int32_t id)
{
    struct fn name = view_fn(view, MENU_NAME_MGR, MENU_NAME_CALL);
    struct fn icon = view_fn(view, MENU_ICON_MGR, MENU_ICON_CALL);
    struct fn none1 = {0, 0, 0, 0}, none2 = {0, 0, 0, 0};
    void *item = (void *)MENU_NEW(0x54);
    MENU_ITEM(item, &name, &none1, &icon, &none2, id, 8);
    MENU_ADD((char *)view + V_LIST, item);
    MENU_FN_FREE(&none2);
    MENU_FN_FREE(&icon);
    MENU_FN_FREE(&none1);
    MENU_FN_FREE(&name);
}

static void show_filters(void *view)
{
    void *list = (char *)view + V_LIST;
    MENU_CLEAR(list);
    add_row(view, FILTER_STOCK);
    MENU_CURSOR(list, FILTER_STOCK, 0);
    if (!mp_menu_filter) {
        stock_step = FIELD(view, V_STEP);
    }
    FIELD(view, V_STEP) = (uintptr_t)mp_menu_no_step;
    mp_menu_filter = 1;
    mp_menu_tab = TAB_FLTR;
}

static void show_tab_machines(void *view, uint32_t tab)
{
    void *list = (char *)view + V_LIST;
    struct vec machines;
    int32_t first_id = -1, matched = 0;
    MENU_CLEAR(list);
    mp_menu_list(&machines, SRC_TRACK_FN((void *)APP_TRACKS((void *)APP_FN())));
    for (int32_t *m = machines.begin; m != machines.end; ++m) {
        int32_t id = *m;
        if (id == -1) continue;
        if (tab == TAB_CPU2 && sample_machine(id)) continue;
        if (tab == TAB_SRC  && !sample_machine(id)) continue;
        add_row(view, id);
        if (first_id < 0) first_id = id;
        if ((uint32_t)id == FIELD(view, V_MACHINE)) {
            MENU_CURSOR(list, id, 0);
            matched = 1;
        }
    }
    if (!matched && first_id >= 0) {
        MENU_CURSOR(list, first_id, 0);
    }
    if (machines.begin)
        MENU_VEC_FREE(machines.begin);
    if (mp_menu_filter && stock_step) {
        FIELD(view, V_STEP) = stock_step;
    }
    mp_menu_filter = 0;
    mp_menu_tab = tab;
}

uint32_t mp_menu_key(void *view, void *event)
{
    uint32_t key = FIELD(event, E_KEY), tapped = FIELD(event, E_FLAGS) & E_TAPPED, taken;
    if (key == KEY_LEFT || key == KEY_RIGHT) {
        if (tapped) {
            uint32_t next = mp_menu_tab;
            if (key == KEY_LEFT  && mp_menu_tab > TAB_CPU2) next = mp_menu_tab - 1;
            if (key == KEY_RIGHT && mp_menu_tab < TAB_FLTR) next = mp_menu_tab + 1;
            if (next != mp_menu_tab) {
                if (next == TAB_FLTR) show_filters(view);
                else                  show_tab_machines(view, next);
                SRC_DIRTY_FN(view);
            }
        }
        return 1;
    }
    if (mp_menu_filter && key == KEY_YES && tapped && FIELD(view, V_MACHINE) == FIELD(view, V_CURRENT)) {
        MENU_CLOSE(view, 0);
        taken = 1;
    } else {
        taken = MENU_KEY_FN(view, event);
    }
    if (mp_menu_back && (key == KEY_YES || key == KEY_NO) && tapped) {
        MENU_PAGE_STEP(mp_menu_back, PAGE_FILTER, 0);
        mp_menu_back = 0;
    }
    return taken;
}

void mp_menu_src_key(void *owner)
{
    void *tracks = (void *)FIELD(owner, P_APP);
    page_owner = owner;
    int32_t track = SRC_TRACK_FN(tracks);
    from_filter_page = track < 8 && MENU_PAGE_FN(tracks, track) == PAGE_FILTER;
}

/* Called by menu.s right after MENU_OPEN_FN constructs the machine menu view (covers EVERY open path,
 * including FUNC+SYN1 while already on SRC!). Always splits CPU 2 synths vs stock samplers cleanly. */
void mp_menu_opened(void *view)
{
    if (!view) return;
    uint32_t cur = FIELD(view, V_MACHINE);
    show_tab_machines(view, sample_machine(cur) ? TAB_SRC : TAB_CPU2);
}

void mp_menu_show(void *src_page)
{
    void *view;
    MENU_SHOW(src_page);
    view = (void *)FIELD(src_page, S_VIEW);
    if (from_filter_page) {
        mp_menu_back = page_owner;
        if (!mp_menu_filter) {
            show_filters(view);
            SRC_DIRTY_FN(view);
        }
    } else if (view) {
        uint32_t cur = FIELD(view, V_MACHINE);
        show_tab_machines(view, sample_machine(cur) ? TAB_SRC : TAB_CPU2);
        SRC_DIRTY_FN(view);
    }
    from_filter_page = 0;
}

static const uint8_t curve[26] = {6, 6, 6, 6, 6, 6, 7, 7, 7, 8, 8, 9, 10, 11, 12, 14, 16, 18, 17, 14, 11, 8, 5, 3, 1, 0};
/* Crisp dual-cycle sawtooth synth icon for the < CPU2 > tab */
static const uint8_t saw_icon[26] = {0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 18, 0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 18, 0, 3, 6, 9};

static void rect(void *screen, int32_t x, int32_t y, int32_t w, int32_t h)
{
    while (h--)
        MENU_HLINE(screen, x, y + h, x + w - 1, 1);
}

void mp_menu_panel(void *screen)
{
    const char *lbl;
    if (mp_menu_tab == TAB_FLTR) {
        for (int32_t c = 0; c < 26; ++c) {
            int32_t next = curve[c < 25 ? c + 1 : c], gap = next > curve[c] ? next - curve[c] : curve[c] - next;
            rect(screen, 24 + c, 31 + (next < curve[c] ? next : curve[c]), 1, gap + 3);
        }
        lbl = "< FLTR >";
    } else if (mp_menu_tab == TAB_CPU2) {
        for (int32_t c = 0; c < 26; ++c) {
            int32_t next = saw_icon[c < 25 ? c + 1 : c], gap = next > saw_icon[c] ? next - saw_icon[c] : saw_icon[c] - next;
            rect(screen, 24 + c, 31 + (next < saw_icon[c] ? next : saw_icon[c]), 1, gap + 2);
        }
        lbl = "< CPU2 >";
    } else {
        fw_blit(screen, MENU_WAVE, 24, 29, 0);
        lbl = "< SRC >";
    }
    MENU_TEXT(screen, MENU_FONT, 37, 11, 2, lbl);
    /* 3 page dots: CPU2 (left), SRC (center), FLTR (right) */
    rect(screen, mp_menu_tab == TAB_CPU2 ? 29 : 30, mp_menu_tab == TAB_CPU2 ? 4 : 5, mp_menu_tab == TAB_CPU2 ? 3 : 1, mp_menu_tab == TAB_CPU2 ? 3 : 1);
    rect(screen, mp_menu_tab == TAB_SRC  ? 36 : 37, mp_menu_tab == TAB_SRC  ? 4 : 5, mp_menu_tab == TAB_SRC  ? 3 : 1, mp_menu_tab == TAB_SRC  ? 3 : 1);
    rect(screen, mp_menu_tab == TAB_FLTR ? 43 : 44, mp_menu_tab == TAB_FLTR ? 4 : 5, mp_menu_tab == TAB_FLTR ? 3 : 1, mp_menu_tab == TAB_FLTR ? 3 : 1);
}

const char *mp_menu_name(int32_t id)
{
    return id == FILTER_STOCK ? "MULTI-MODE" : (const char *)MENU_NAME_FN(id);
}
