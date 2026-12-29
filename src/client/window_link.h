#ifndef TT_WINDOW_LINK_H
#define TT_WINDOW_LINK_H
#include "target.h"

/* Only processes matching the chosen TT executable in this user's session.
   A visible TT window can be in the audio process itself or a parent. */
enum { TT_TREE_CAP = 16 * TT_MAX_INSTANCES };
typedef struct {
    TTInstance key;
    DWORD parent;
    BOOL visible, hidden_main;
} TTNode;

typedef struct { TTNode node[TT_TREE_CAP]; unsigned count; } TTTree;

static inline int tt_node(const TTTree *tree, DWORD pid) {
    if (pid)
        for (unsigned i = 0; i < tree->count; ++i)
            if (tree->node[i].key.pid == pid) return (int)i;
    return -1;
}

static inline int tt_parent(const TTTree *tree, const TTNode *child) {
    int p = tt_node(tree, child->parent);
    /* Windows can reuse a PID after an application's real parent exits. */
    if (p < 0 || CompareFileTime(&tree->node[p].key.created, &child->key.created) >= 0) return -1;
    return p;
}

static inline void tt_link_windows(const TTTree *tree, TTInstanceList *out) {
    out->clients = 0;
    ZeroMemory(out->owners,sizeof(out->owners));
    if (out->incomplete) return;
    for (unsigned k = 0; k < tree->count; ++k) {
        const TTNode *n = &tree->node[k];
        if (n->visible || n->hidden_main || tt_parent(tree, n) < 0) ++out->clients;
    }
    for (unsigned i = 0; i < out->count; ++i) {
        out->owners[i] = (TTInstance){0};
        int k = tt_node(tree, out->rows[i].pid);
        if (k < 0 || !tt_instance_equal(&out->rows[i], &tree->node[k].key)) continue;
        while (k >= 0 && !tree->node[k].visible) {
            if (tree->node[k].hidden_main) { k = -1; break; }
            k = tt_parent(tree, &tree->node[k]);
        }
        if (k >= 0) out->owners[i] = tree->node[k].key;
    }
    /* One common window cannot unambiguously select several audio workers.
       Keep all rows available for manual selection in that case. */
    BOOL ambiguous[TT_MAX_INSTANCES] = {0};
    for (unsigned i = 0; i < out->count; ++i)
        for (unsigned j = 0; j < i; ++j)
            if (tt_instance_equal(&out->owners[i], &out->owners[j]))
                ambiguous[i] = ambiguous[j] = TRUE;
    for (unsigned i = 0; i < out->count; ++i)
        if (ambiguous[i]) out->owners[i] = (TTInstance){0};
}
#endif
