# Enumerator.new(size): nil / a callable / Float::INFINITY as given, anything else through #to_int (TypeError
# otherwise, a Float truncates).  Enumerator::Product: unknown keywords, the size from the first unknown or infinite
# factor.  Marshal's own tables are private constants (only MAJOR_VERSION / MINOR_VERSION show).
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message}"; end
o = Object.new; def o.to_int = 7
t(:sizes) { [Enumerator.new(1.5) {}.size, Enumerator.new(nil) {}.size, Enumerator.new(Float::INFINITY) {}.size, Enumerator.new(-> { 3 }) {}.size, Enumerator.new(1 << 70) {}.size, Enumerator.new(o) {}.size] }
t(:size_str) { Enumerator.new("42") {} }
t(:size_obj) { Enumerator.new(Object.new) {} }
t(:product_kw) { Enumerator::Product.new(1..3, foo: 1, bar: 2) }
t(:product_kw1) { Enumerator::Product.new(1..3, foo: 1) }
t(:product_size) { [Enumerator.product(1.., "a".."c").size, Enumerator.product(1..3, [1, 2]).size, Enumerator.product([], 1..).size, Enumerator.product("a".."c", 1..).size] }
t(:marshal_consts) { Marshal.constants.sort }
