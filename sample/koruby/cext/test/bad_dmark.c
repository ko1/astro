/* Negative control for run.sh: a dmark that allocates (forbidden in CRuby too).  koruby must abort with
 * "allocation or collection during a GC" instead of placing the object in a space being copied. */
#include <ruby.h>

struct bad { VALUE keep; };
static void bad_mark(void *p) { ((struct bad *)p)->keep = rb_str_new_cstr("allocated in dmark"); }
static void bad_free(void *p) { xfree(p); }
static size_t bad_size(const void *p) { return sizeof(struct bad); }
static const rb_data_type_t bad_type = {
    "cext_bad_dmark", { bad_mark, bad_free, bad_size, }, 0, 0, RUBY_TYPED_FREE_IMMEDIATELY,
};
static VALUE
bad_alloc(VALUE klass)
{
    struct bad *b;
    VALUE obj = TypedData_Make_Struct(klass, struct bad, &bad_type, b);
    b->keep = Qnil;
    return obj;
}

/* collects from inside an extension call, where the C API is open to dmark */
static VALUE
bad_churn(VALUE self, VALUE n)
{
    for (long i = 0; i < NUM2LONG(n); i++) rb_str_new_cstr("churn");
    return Qnil;
}

void
Init_cext_bad_dmark(void)
{
    VALUE k = rb_define_class("CextBadDmark", rb_cObject);
    rb_define_alloc_func(k, bad_alloc);
    rb_define_singleton_method(k, "churn", bad_churn, 1);
}
