#ifndef TT_SELECTION_H
#define TT_SELECTION_H
#include "../audio/controller.h"
#include <string.h>

/* Session-only state. No account IDs, saved credentials or cross-launch aliases. */
typedef struct {
    TTInstance key, owner;
    BOOL checked, holding, has_config, error;
    int held_rate;
    unsigned auto_failures;
    ULONGLONG next_hold;
    AudioConfig config;
    wchar_t note[33], label[80], detail[176];
    HWND window;
} TTSlot;

typedef struct {
    TTSlot slot[TT_MAX_INSTANCES];
    unsigned count;
    int focus;
    BOOL seen, incomplete, preselected;
    TTTargetCode scan;
} TTRoster;

static inline int tt_slot_index(const TTRoster *list, const TTInstance *key) {
    for (unsigned i = 0; i < list->count; ++i)
        if (tt_instance_equal(&list->slot[i].key, key)) return (int)i;
    return -1;
}

static inline TTSlot *tt_focused(TTRoster *list) {
    return list->focus >= 0 && (unsigned)list->focus < list->count ? &list->slot[list->focus] : NULL;
}

static inline void tt_stop_slot(TTSlot *s) {
    s->holding = FALSE;
    s->held_rate = 0;
    s->auto_failures = 0;
    s->next_hold = 0;
}

static inline unsigned tt_checked(const TTRoster *list) {
    unsigned n = 0;
    for (unsigned i = 0; i < list->count; ++i) n += !!list->slot[i].checked;
    return n;
}

/* Preserve rows in launch order even if a system snapshot changes order.
   Never transfer a checkbox, a nickname or a hold to a reused PID. */
static inline BOOL tt_sync_roster(TTRoster *list, const TTInstanceList *fresh, TTTargetCode code) {
    TTSlot *focus = tt_focused(list);
    TTInstance prior = focus ? focus->key : (TTInstance){0};
    BOOL changed = list->scan != code || list->incomplete != fresh->incomplete;
    list->scan = code;
    list->incomplete = fresh->incomplete;
    if (code == TT_TARGET_SYSTEM) {
        for (unsigned i=0;i<list->count;++i) {
            TTSlot *s=&list->slot[i];
            changed |= s->owner.pid != 0;
            s->owner=(TTInstance){0};
            s->window=NULL;
            s->label[0]=0;
            if (list->preselected) s->checked=FALSE;
        }
        list->preselected=FALSE;
        return changed;
    }
    unsigned kept = 0;
    for (unsigned i = 0; i < list->count; ++i) {
        const TTInstance *old = &list->slot[i].key;
        BOOL keep = FALSE;
        for (unsigned j = 0; j < fresh->count; ++j)
            if (tt_instance_equal(old, &fresh->rows[j])) { keep = TRUE; break; }
        /* An inaccessible process is not evidence of an exit. Every operation
           still revalidates its creation time before acting on the old row. */
        for (unsigned j = 0; !keep && j < fresh->unavailable_count; ++j)
            if (old->pid == fresh->unavailable[j]) keep = TRUE;
        if (keep) {
            if (kept != i) list->slot[kept] = list->slot[i];
            ++kept;
        }
    }
    changed |= (kept != list->count);
    list->count = kept;
    BOOL single = fresh->count == 1 && !fresh->incomplete &&
        (fresh->processes == 1 || (fresh->clients == 1 && fresh->owners[0].pid));
    if (list->preselected && (!single || !kept)) {
        if (kept) list->slot[0].checked = FALSE;
        list->preselected = FALSE;
        changed = TRUE;
    }
    for (unsigned j = 0; j < fresh->count && list->count < TT_MAX_INSTANCES; ++j) {
        const TTInstance *key = &fresh->rows[j];
        if (tt_slot_index(list, key) >= 0) continue;
        unsigned index = list->count++;
        while (index && CompareFileTime(&list->slot[index - 1].key.created, &key->created) > 0) {
            list->slot[index] = list->slot[index - 1];
            --index;
        }
        TTSlot *slot = &list->slot[index];
        memset(slot, 0, sizeof(*slot));
        slot->key = *key;
        slot->checked = !list->seen && single;
        if (slot->checked) list->preselected = TRUE;
        changed = TRUE;
    }
    for (unsigned i = 0; i < list->count; ++i) {
        TTSlot *s = &list->slot[i];
        TTInstance owner={0};
        if (!fresh->incomplete)
            for (unsigned j = 0; j < fresh->count; ++j)
                if (tt_instance_equal(&s->key, &fresh->rows[j])) { owner = fresh->owners[j]; break; }
        if ((s->owner.pid || owner.pid) && !tt_instance_equal(&s->owner,&owner)) {
            s->window=NULL;
            s->label[0]=0;
            changed=TRUE;
        }
        s->owner=owner;
    }
    if (list->count) list->seen = TRUE;
    list->focus = tt_slot_index(list, &prior);
    if (list->focus < 0 && list->count) {
        list->focus = 0;
        for (unsigned i = 0; i < list->count; ++i)
            if (list->slot[i].checked) { list->focus = (int)i; break; }
    }
    return changed;
}
#endif
