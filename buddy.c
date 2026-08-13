#include "buddy.h"
#include <stdlib.h>

#define MAX_ORD 32
#define PAGE_BYTES 4096

static char *g_base = NULL;
static int g_npages = 0;
static int g_maxorder = 0; /* log2(npages); max valid rank = g_maxorder + 1 */

static int *g_hdr = NULL;   /* hdr[i] = order of the block that starts at page i */
static char *g_state = NULL;/* 0 = allocated (or no block), 1 = free block */
static int *g_next = NULL;
static int *g_prev = NULL;
static int g_free_head[MAX_ORD + 1];

/* Free lists are sorted ascending by page index; head is always the lowest. */
static void list_remove(int o, int idx) {
    int nxt = g_next[idx];
    int prv = g_prev[idx];
    if (prv == -1) g_free_head[o] = nxt;
    else g_next[prv] = nxt;
    if (nxt != -1) g_prev[nxt] = prv;
    g_next[idx] = -1;
    g_prev[idx] = -1;
}

static void list_insert(int o, int idx) {
    int cur = g_free_head[o];
    int prev = -1;
    while (cur != -1 && cur < idx) {
        prev = cur;
        cur = g_next[cur];
    }
    if (prev == -1) {
        g_prev[idx] = -1;
        g_next[idx] = g_free_head[o];
        if (g_free_head[o] != -1) g_prev[g_free_head[o]] = idx;
        g_free_head[o] = idx;
    } else {
        g_next[idx] = g_next[prev];
        g_prev[idx] = prev;
        if (g_next[prev] != -1) g_prev[g_next[prev]] = idx;
        g_next[prev] = idx;
    }
}

static int page_index(const void *p) {
    long off = (const char *)p - g_base;
    if (off < 0) return -1;
    int pi = (int)(off / PAGE_BYTES);
    if (pi >= g_npages) return -1;
    return pi;
}

int init_page(void *p, int pgcount) {
    g_base = (char *)p;
    g_npages = pgcount;
    if (pgcount <= 0) {
        g_npages = 0;
        return OK;
    }

    int mo = 0;
    while ((1 << (mo + 1)) <= pgcount) mo++;
    g_maxorder = mo;

    g_hdr = (int *)malloc(sizeof(int) * g_npages);
    g_state = (char *)malloc(sizeof(char) * g_npages);
    g_next = (int *)malloc(sizeof(int) * g_npages);
    g_prev = (int *)malloc(sizeof(int) * g_npages);

    for (int i = 0; i < g_npages; i++) {
        g_hdr[i] = 0;
        g_state[i] = 0;
        g_next[i] = -1;
        g_prev[i] = -1;
    }
    for (int o = 0; o <= MAX_ORD; o++) g_free_head[o] = -1;

    /* Whole managed region is one free block of the largest order. */
    g_hdr[0] = mo;
    g_state[0] = 1;
    list_insert(mo, 0);

    return OK;
}

void *alloc_pages(int rank) {
    if (rank < 1 || rank > g_maxorder + 1) return (void *)(long)(-EINVAL);
    if (g_npages == 0) return (void *)(long)(-ENOSPC);

    int order = rank - 1;
    int o = order;
    while (o <= g_maxorder && g_free_head[o] == -1) o++;
    if (o > g_maxorder) return (void *)(long)(-ENOSPC);

    int idx = g_free_head[o];
    list_remove(o, idx);

    while (o > order) {
        int half = 1 << (o - 1);
        int upper = idx + half;
        g_hdr[upper] = o - 1;
        g_state[upper] = 1;
        list_insert(o - 1, upper);
        o = o - 1;
    }

    g_hdr[idx] = order;
    g_state[idx] = 0;
    return (void *)(g_base + (long)idx * PAGE_BYTES);
}

int return_pages(void *p) {
    int pi = page_index(p);
    if (pi < 0 || pi >= g_npages) return -EINVAL;
    if (g_state[pi] != 0) return -EINVAL; /* not an allocated block start */

    int o = g_hdr[pi];
    g_state[pi] = 1;
    list_insert(o, pi);

    while (o < g_maxorder) {
        int buddy = pi ^ (1 << o);
        if (buddy >= 0 && buddy < g_npages &&
            g_state[buddy] == 1 && g_hdr[buddy] == o) {
            list_remove(o, buddy);
            list_remove(o, pi);
            int newstart = pi & ~(1 << o);
            o = o + 1;
            pi = newstart;
            g_hdr[pi] = o;
            g_state[pi] = 1;
            list_insert(o, pi);
        } else {
            break;
        }
    }

    return OK;
}

int query_ranks(void *p) {
    int pi = page_index(p);
    if (pi < 0 || pi >= g_npages) return -EINVAL;
    for (int o = g_maxorder; o >= 0; o--) {
        int start = (pi >> o) << o;
        if (start >= 0 && start < g_npages && g_hdr[start] == o) {
            return o + 1;
        }
    }
    return -EINVAL;
}

int query_page_counts(int rank) {
    if (rank < 1 || rank > g_maxorder + 1) return -EINVAL;
    int o = rank - 1;
    int cnt = 0;
    for (int idx = g_free_head[o]; idx != -1; idx = g_next[idx]) cnt++;
    return cnt;
}
