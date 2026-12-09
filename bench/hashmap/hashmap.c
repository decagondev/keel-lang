/* bench/hashmap (KEEL-061, KEEL-095, KEEL-132): std.map's algorithm (std/map.kl) in C, with the
 * same 40 000 inserts and 2^24 lookups as hashmap.kl. Keys and values are dense arrays, in the
 * order inserted, grown by doubling as std.vec's are; the index is a table of slots, each empty, a
 * tombstone, or full with a key, its position in the arrays and its home. A key's home is its
 * Fibonacci hash modulo the table size; the table starts at 8 slots and doubles, without
 * tombstones, when filled slots would pass three quarters. As std.map does, an insert of a new
 * key looks it up, appends it, then gives the index its position (which looks it up again). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define KEYS 40000u
#define LOOKUPS 16777216u

enum { EMPTY, REMOVED, FULL };

struct slot {
    int tag;
    uint64_t key;
    size_t index, home;
};

struct table {
    struct slot *slots;
    size_t n, used, filled;
};

struct vec {
    uint64_t *ptr;
    size_t len, cap;
};

struct map {
    struct table index;
    struct vec keys, vals;
};

static int push(struct vec *v, uint64_t x) {
    if (v->len == v->cap) {
        size_t cap = v->cap == 0 ? 4 : v->cap * 2;
        uint64_t *grown = realloc(v->ptr, cap * sizeof *grown);
        if (grown == NULL) return 0;
        v->ptr = grown;
        v->cap = cap;
    }
    v->ptr[v->len++] = x;
    return 1;
}

static uint64_t fib(uint64_t x) { return x * 11400714819323198485ULL; }

static size_t home(const struct table *m, uint64_t key) { return (size_t)(fib(key) % m->n); }

static size_t step(const struct table *m, size_t h, size_t d) {
    return d >= m->n - h ? d - (m->n - h) : h + d;
}

static int with_slots(struct table *m, size_t n) {
    m->slots = malloc(n * sizeof *m->slots);
    if (m->slots == NULL) return 0;
    for (size_t i = 0; i < n; ++i) m->slots[i].tag = EMPTY;
    m->n = n;
    m->used = m->filled = 0;
    return 1;
}

static long find(const struct table *m, uint64_t key) {
    size_t h = home(m, key);
    for (size_t d = 0; d < m->n; ++d) {
        size_t p = step(m, h, d);
        if (m->slots[p].tag == EMPTY) return -1;
        if (m->slots[p].tag == FULL && m->slots[p].key == key) return (long)p;
    }
    return -1;
}

static void place(struct table *m, uint64_t key, size_t index) {
    size_t h = home(m, key);
    for (size_t d = 0; d < m->n; ++d) {
        size_t p = step(m, h, d);
        if (m->slots[p].tag != FULL) {
            if (m->slots[p].tag == EMPTY && m->filled < m->n) m->filled++;
            m->slots[p] = (struct slot){FULL, key, index, h};
            m->used++;
            return;
        }
    }
}

static int grow(struct table *m) {
    struct table b;
    if (!with_slots(&b, m->n * 2)) return 0;
    for (size_t i = 0; i < m->n; ++i)
        if (m->slots[i].tag == FULL) place(&b, m->slots[i].key, m->slots[i].index);
    free(m->slots);
    *m = b;
    return 1;
}

static int index_insert(struct table *m, uint64_t key, size_t index) {
    long i = find(m, key);
    if (i >= 0) {
        m->slots[i].index = index;
        return 1;
    }
    if ((m->filled >= m->n - m->n / 4 || m->used >= m->n - 1) && !grow(m)) return 0;
    place(m, key, index);
    return 1;
}

static int insert(struct map *m, uint64_t key, uint64_t value) {
    long i = find(&m->index, key);
    if (i >= 0) {
        m->vals.ptr[m->index.slots[i].index] = value;
        return 1;
    }
    size_t n = m->keys.len;
    if (!push(&m->vals, value)) return 0;
    if (!push(&m->keys, key)) {
        m->vals.len--;
        return 0;
    }
    if (!index_insert(&m->index, key, n)) {
        m->keys.len--;
        m->vals.len--;
        return 0;
    }
    return 1;
}

static uint64_t next(uint64_t x) {
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return x;
}

static uint64_t key_of(uint64_t s) { return s % 80000 * 2 + 1; }

int main(void) {
    struct map m = {.keys = {NULL, 0, 0}, .vals = {NULL, 0, 0}};
    if (!with_slots(&m.index, 8)) return 1;
    uint64_t seed = 88172645463325252ULL, check = 0;
    for (uint32_t k = 0; k < KEYS; ++k) {
        seed = next(seed);
        (void)insert(&m, key_of(seed), seed);
    }
    for (uint32_t n = 0; n < LOOKUPS; ++n) {
        seed = next(seed);
        long i = find(&m.index, key_of(seed));
        check = i >= 0 ? check + m.vals.ptr[m.index.slots[i].index] : check * 3 + 1;
    }
    printf("%llu\n", (unsigned long long)check);
    free(m.index.slots);
    free(m.keys.ptr);
    free(m.vals.ptr);
    return 0;
}
