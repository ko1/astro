/* aro_gc_object_containing on a non-moving backend: which addresses map to which object, and that objects found
 * only through ambiguous root words survive a collection while the rest are reclaimed.
 *   sh test/run.sh mark */
#include <stdio.h>
#include <stdlib.h>
#include "context.h"
#include "gc.h"

uintptr_t t_roots[16];
size_t    t_nroots;
static int fails;

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

static TNode *
node(CTX *c, size_t payload, TNode *next)
{
    TNode *const n = aro_gc_alloc_raw(c, payload);
    n->head.flags = T_NODE;
    n->next = (ARO_VALUE)next;
    return n;
}

int
main(void)
{
    CTX ctx = {0}, *const c = &ctx;
    aro_gc_init(c);

    int on_stack;
    CHECK(aro_gc_object_containing(c, &on_stack) == NULL);
    CHECK(aro_gc_object_containing(c, NULL) == NULL);
    CHECK(aro_gc_object_containing(c, (void *)(uintptr_t)0x10) == NULL);

    TNode *const b = node(c, 40, NULL);          /* small, reached only through a */
    TNode *const a = node(c, 24, b);             /* small, an interior root word */
    TNode *const g = node(c, 24, NULL);          /* garbage */
    TNode *const big = node(c, 100000, NULL);    /* large, an interior root word far into it */
    TNode *const lg = node(c, 50000, NULL);      /* large garbage */
    char *const byt = aro_gc_alloc_byte_raw(c, 200);   /* byte payload, rooted by its first byte */

    CHECK(aro_gc_object_containing(c, a) == a);
    CHECK(aro_gc_object_containing(c, (char *)a + 20) == a);
    CHECK(aro_gc_object_containing(c, (char *)big + 99999) == big);
    CHECK(aro_gc_object_containing(c, byt + 199) == byt);
    CHECK(aro_gc_object_containing(c, (char *)((uintptr_t)a & ~(uintptr_t)(16 * 1024 - 1)) + 1) == NULL);   /* page header */
    CHECK(aro_gc_object_containing(c, (char *)big - 1) == NULL);                                           /* large header */

    t_roots[t_nroots++] = (uintptr_t)a + 12;
    t_roots[t_nroots++] = (uintptr_t)big + 70000;
    t_roots[t_nroots++] = (uintptr_t)byt;
    t_roots[t_nroots++] = 0x12345;               /* not a heap address */
    t_roots[t_nroots++] = (uintptr_t)&on_stack;
    aro_gc_collect(c);

    CHECK(aro_gc_object_containing(c, a) == a);
    CHECK(aro_gc_object_containing(c, b) == b);
    CHECK(aro_gc_object_containing(c, big) == big);
    CHECK(aro_gc_object_containing(c, byt) == byt);
    CHECK(aro_gc_object_containing(c, g) == NULL);    /* swept: its slot is free */
    CHECK(aro_gc_object_containing(c, lg) == NULL);   /* swept: unmapped, gone from the page table */
    CHECK(a->next == (ARO_VALUE)b && b->head.flags == T_NODE);

    /* churn: many large objects come and go; the table must not grow without bound or lose live entries */
    for (int i = 0; i < 20000; i++) {
        (void)node(c, 20000 + (size_t)(i % 7) * 4096, NULL);
        if (i % 500 == 0) aro_gc_collect(c);
    }
    aro_gc_collect(c);
    CHECK(aro_gc_object_containing(c, (char *)big + 5) == big);
    CHECK(aro_gc_object_containing(c, a) == a);

    t_nroots = 0;
    aro_gc_collect(c);
    CHECK(aro_gc_object_containing(c, a) == NULL);
    CHECK(aro_gc_object_containing(c, big) == NULL);

    aro_gc_fini(c);
    printf("%s: object_containing %s\n", aro_gc_backend_name, fails ? "FAILED" : "ok");
    return fails != 0;
}
