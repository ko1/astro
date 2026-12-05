/* nogc_kind.ql fixture: expected BAD 4 (gc_hash in a table, gc_hash assigned, gc_walk_cb direct, gc_walk_cb through
 * walk_func), UNCHECKED 2 (a hash member from a variable, a walk callback from a variable), ok 3 */
#include <stddef.h>
#include <stdbool.h>
typedef unsigned long node_hash_t;
struct Node;
typedef node_hash_t (*node_hash_func_t)(struct Node *n);
typedef bool (*node_walk_fn_t)(struct Node *n, void *a);
typedef void (*node_walk_func_t)(struct Node *n, node_walk_fn_t fn, void *a);
struct NodeKind { node_hash_func_t hash_func; node_hash_func_t hopt_func; node_walk_func_t walk_func; };
struct Node { const struct NodeKind *kind; };

void *korb_alloc(size_t n);
node_hash_func_t some_hash;
node_walk_fn_t some_walk;

static node_hash_t ok_hash(struct Node *n) { return (node_hash_t)n; }
static node_hash_t gc_hash(struct Node *n) { return (node_hash_t)korb_alloc(8); }       /* BAD */
static void ok_walk(struct Node *n, node_walk_fn_t fn, void *a) { fn(n, a); }          /* calls fn: no-GC by the type */
static bool ok_walk_cb(struct Node *n, void *a) { return n != NULL; }
static bool gc_walk_cb(struct Node *n, void *a) { return korb_alloc(8) != NULL; }       /* BAD */

const struct NodeKind kind_ok  = { .hash_func = ok_hash, .hopt_func = ok_hash, .walk_func = ok_walk };   /* ok 3 */
const struct NodeKind kind_bad = { .hash_func = gc_hash, .hopt_func = 0, .walk_func = 0 };            /* BAD 1 */
void set_bad(struct NodeKind *k) { k->hash_func = gc_hash; }                                             /* BAD 2 */
void set_var(struct NodeKind *k) { k->hopt_func = some_hash; }                                           /* UNCHECKED 1 */

void korb_node_walk(struct Node *n, node_walk_fn_t fn, void *a) { if (n && fn(n, a)) n->kind->walk_func(n, fn, a); }
void use_ok(struct Node *n) { korb_node_walk(n, ok_walk_cb, NULL); }                                      /* ok */
void use_bad(struct Node *n) { korb_node_walk(n, gc_walk_cb, NULL); }                                     /* BAD 3 */
void use_bad_ptr(struct Node *n) { (*n->kind->walk_func)(n, gc_walk_cb, NULL); }                         /* BAD 4 */
void use_var(struct Node *n) { korb_node_walk(n, some_walk, NULL); }                                      /* UNCHECKED 2 */
