#include "focus.h"
#include "config.h"
#include "guest.h"
#include "host.h"
#include "platform.h"
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
bool fm_guest_readable(uint32_t address, uint32_t length, bool write_access) {
    if (!address || !length) return false;
    const unsigned char *p = (const unsigned char *)(uintptr_t)(FM_GUEST_BASE + address);
    size_t done = 0;
    while (done < length) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(p + done, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
        if (write_access) {
            DWORD prot = mbi.Protect & 0xffu;
            if (prot != PAGE_READWRITE && prot != PAGE_WRITECOPY && prot != PAGE_EXECUTE_READWRITE && prot != PAGE_EXECUTE_WRITECOPY) return false;
        }
        size_t off = (size_t)((p + done) - (const unsigned char *)mbi.BaseAddress);
        done = off + mbi.RegionSize;
    }
    return true;
}
#else
#include <sys/mman.h>
bool fm_guest_readable(uint32_t address, uint32_t length, bool write_access) {
    (void)write_access;
    if (!address || !length) return false;
    const unsigned char *p = (const unsigned char *)(uintptr_t)(FM_GUEST_BASE + address);
    uintptr_t page = (uintptr_t)p & ~(uintptr_t)0xfffu;
    size_t span = ((uintptr_t)p + length - page + 0xfffu) & ~(size_t)0xfffu;
    return msync((void *)page, span, MS_ASYNC) == 0;
}
#endif

typedef struct FmSnap {
    uint16_t act_st, act_no;
    uint32_t flags, actflag0, actflag1, held0, held1, req0, req1, stick, pad_held, pad_trig;
    uint32_t state_a, state_b, ig_flag, busy;
    uint32_t timer_a, timer_b, ig_t0, ig_t1, yaw, pitch;
} FmSnap;

typedef struct FmHookSpec {
    uint32_t address;
    uint32_t prologue;
    const char *name;
    const char *label;
    BcHostFn fn;
} FmHookSpec;

static FmSnap g_last;
static bool g_have_last;
static uint32_t g_frame;
static uint32_t g_checked_player;
static uint32_t g_hooked_address[3];
static uint32_t g_hook_id[3];

static float bits_to_float(uint32_t bits) {
    float v;
    memcpy(&v, &bits, sizeof v);
    return v;
}
static unsigned timer_class(uint32_t bits) {
    float v = bits_to_float(bits);
    if (!(v > 0.0f)) return 0u;
    if (v <= 16.0f) return 1u;
    if (v <= 18.0f) return 2u;
    return 3u;
}
static uint32_t local_player(void) {
    if (!fm_guest_readable(FM_G_SGAMECONTROL, 4u, false) || !fm_guest_readable(FM_G_SPLAYER, 4u, false)) return 0u;
    uint32_t gc = fm_ld32(FM_G_SGAMECONTROL);
    uint32_t sp = fm_ld32(FM_G_SPLAYER);
    if (!gc || !sp || !fm_guest_readable(gc + FM_GC_SLOT, 4u, false) || !fm_guest_readable(sp, FM_SP_PLAYERS + 16u, false)) return 0u;
    uint32_t slot = fm_ld32(gc + FM_GC_SLOT);
    if (slot >= 4u) return 0u;
    uint32_t player = fm_ld32(sp + FM_SP_PLAYERS + slot * 4u);
    if (!player || !fm_guest_readable(player + FM_PL_ZONE, 1u, false)) return 0u;
    uint8_t zone = fm_ld8(player + FM_PL_ZONE);
    if (g_config.only_in_quest && (zone == 0u || zone == 0xffu)) return 0u;
    return player;
}
static void take_snapshot(uint32_t p, FmSnap *s) {
    s->act_st = fm_ld16(p + FM_PL_ACT_ST);
    s->act_no = fm_ld16(p + FM_PL_ACT_NO);
    s->flags = fm_ld32(p + FM_PL_FLAGS);
    s->actflag0 = fm_ld32(p + FM_PL_ACTFLAG0);
    s->actflag1 = fm_ld32(p + FM_PL_ACTFLAG1);
    s->held0 = fm_ld32(p + FM_PL_HELD0);
    s->held1 = fm_ld32(p + FM_PL_HELD1);
    s->req0 = fm_ld32(p + FM_PL_REQ0);
    s->req1 = fm_ld32(p + FM_PL_REQ1);
    s->stick = fm_ld32(p + FM_PL_STICK);
    s->pad_held = fm_ld32(p + FM_PL_PAD_HELD);
    s->pad_trig = fm_ld32(p + FM_PL_PAD_TRIG);
    s->state_a = fm_ld32(p + FM_PL_STATE_A);
    s->state_b = fm_ld32(p + FM_PL_STATE_B);
    s->ig_flag = fm_ld32(p + FM_PL_IG_FLAG);
    s->busy = fm_ld8(p + FM_PL_BUSY);
    s->timer_a = fm_ld32(p + FM_PL_TIMER_A);
    s->timer_b = fm_ld32(p + FM_PL_TIMER_B);
    s->ig_t0 = fm_ld32(p + FM_PL_IG_TIMER0);
    s->ig_t1 = fm_ld32(p + FM_PL_IG_TIMER1);
    s->yaw = fm_ld32(p + FM_PL_AIM_YAW);
    s->pitch = fm_ld32(p + FM_PL_AIM_PITCH);
}
static bool snapshot_changed(const FmSnap *a, const FmSnap *b) {
    return a->act_st != b->act_st || a->act_no != b->act_no || a->flags != b->flags ||
           a->actflag0 != b->actflag0 || a->actflag1 != b->actflag1 ||
           a->held0 != b->held0 || a->held1 != b->held1 || a->req0 != b->req0 || a->req1 != b->req1 ||
           a->stick != b->stick || a->pad_held != b->pad_held || a->pad_trig != b->pad_trig ||
           a->state_a != b->state_a || a->state_b != b->state_b || a->ig_flag != b->ig_flag || a->busy != b->busy ||
           timer_class(a->timer_a) != timer_class(b->timer_a) || timer_class(a->timer_b) != timer_class(b->timer_b) ||
           (a->ig_t0 == 0u) != (b->ig_t0 == 0u) || (a->ig_t1 == 0u) != (b->ig_t1 == 0u);
}
static void report(const char *label, const FmSnap *s) {
    if (!g_mh.log) return;
    g_mh.log("[focusmode] f=%u t=%llums %s act=%04x:%03u aim=%u flags=%08x aflags=%08x/%08x held=%08x/%08x req=%08x/%08x stick=%08x pad=%08x/%08x busy=%02x tA=%.1f/%u tB=%.1f/%u ig=%08x/%.1f/%.1f yaw=%08x pitch=%.2f\n",
             (unsigned)g_frame, (unsigned long long)bc_now_ms(), label, (unsigned)s->act_st, (unsigned)s->act_no,
             (unsigned)(s->flags & 1u), (unsigned)s->flags, (unsigned)s->actflag0, (unsigned)s->actflag1,
             (unsigned)s->held0, (unsigned)s->held1, (unsigned)s->req0, (unsigned)s->req1,
             (unsigned)s->stick, (unsigned)s->pad_held, (unsigned)s->pad_trig, (unsigned)s->busy,
             bits_to_float(s->timer_a), (unsigned)s->state_a, bits_to_float(s->timer_b), (unsigned)s->state_b,
             (unsigned)s->ig_flag, bits_to_float(s->ig_t0), bits_to_float(s->ig_t1),
             (unsigned)s->yaw, bits_to_float(s->pitch));
}
static void observe(uint32_t player, const char *label, bool count_frame) {
    if (!g_config.enabled || !player) return;
    uint32_t local = local_player();
    if (!local || local != player) return;
    if (player != g_checked_player) {
        if (!fm_guest_readable(player, FM_PL_SIZE, false)) return;
        g_checked_player = player;
    }
    if (count_frame) ++g_frame;
    FmSnap s;
    take_snapshot(player, &s);
    if (!g_have_last || snapshot_changed(&g_last, &s)) {
        report(label, &s);
        g_last = s;
        g_have_last = true;
    }
}

static void hook_update(BcCpu *cpu) {
    uint32_t player = cpu ? cpu->r[0] : 0u;
    if (g_host.fnhook_call_original) g_host.fnhook_call_original(cpu, FM_FN_PL_UPDATE);
    observe(player, "update", true);
}
static void hook_status(BcCpu *cpu) {
    uint32_t player = cpu ? cpu->r[0] : 0u;
    if (g_host.fnhook_call_original) g_host.fnhook_call_original(cpu, FM_FN_PL_STATUS);
    observe(player, "status", false);
}
static void hook_aimflag(BcCpu *cpu) {
    uint32_t player = cpu ? cpu->r[0] : 0u;
    if (g_host.fnhook_call_original) g_host.fnhook_call_original(cpu, FM_FN_AIM_FLAG);
    observe(player, "aimflag", false);
}

bool fm_focus_install(void) {
    if (!g_host.fnhook_set || !g_host.fnhook_get || !g_host.fnhook_call_original || !g_host.hle_register) {
        if (g_mh.log) g_mh.log("[focusmode] required host hook functions missing; module inactive\n");
        return false;
    }
    const FmHookSpec specs[3] = {
        {FM_FN_PL_UPDATE, FM_PL_UPDATE_PROLOGUE, "focusmode:update", "player update", hook_update},
        {FM_FN_PL_STATUS, FM_PL_STATUS_PROLOGUE, "focusmode:status", "player status", hook_status},
        {FM_FN_AIM_FLAG, FM_AIM_FLAG_PROLOGUE, "focusmode:aimflag", "aim flag", hook_aimflag},
    };
    unsigned installed = 0;
    for (unsigned i = 0; i < 3u; ++i) {
        const FmHookSpec *h = &specs[i];
        if (!fm_guest_readable(h->address, 16u, false) || fm_ld32(h->address) != h->prologue) {
            if (g_mh.log) g_mh.log("[focusmode] %s signature mismatch at 0x%x; skipped\n", h->label, (unsigned)h->address);
            continue;
        }
        uint32_t existing = g_host.fnhook_get(h->address);
        if (existing != 0u) {
            if (g_mh.log) g_mh.log("[focusmode] %s already hooked (id %u); skipped\n", h->label, (unsigned)existing);
            continue;
        }
        uint32_t id = g_host.hle_register(h->name, h->fn);
        if (!id || !g_host.fnhook_set(h->address, id)) {
            if (g_mh.log) g_mh.log("[focusmode] failed to hook %s\n", h->label);
            continue;
        }
        if (g_host.fnhook_get(h->address) != id) {
            if (g_mh.log) g_mh.log("[focusmode] hook verification failed for %s; rolled back\n", h->label);
            g_host.fnhook_set(h->address, 0u);
            continue;
        }
        g_hooked_address[i] = h->address;
        g_hook_id[i] = id;
        ++installed;
        if (g_mh.log) g_mh.log("[focusmode] hooked %s at 0x%x\n", h->label, (unsigned)h->address);
    }
    return installed != 0u;
}
void fm_focus_remove(void) {
    for (unsigned i = 0; i < 3u; ++i) {
        if (g_hooked_address[i] && g_host.fnhook_set) {
            if (g_host.fnhook_get && g_host.fnhook_get(g_hooked_address[i]) == g_hook_id[i])
                g_host.fnhook_set(g_hooked_address[i], 0u);
            g_hooked_address[i] = 0;
            g_hook_id[i] = 0;
        }
    }
    if (g_mh.log) g_mh.log("[focusmode] hooks removed\n");
}
