# Object#extend on a plain object's singleton skips the global method-cache flush when no lookup from
# that singleton resolved one of the module's names (Redmine: ~1000 flushes per iteration).  Every
# answer cached before the extend must still change after it.
class Foo
  def bar = :foo_bar
  def baz = :foo_baz
end
module M
  def bar = :m_bar
  def method_missing(n, *) = n == :nope ? :m_mm : super
  def respond_to_missing?(n, p = false) = n == :nope || super
end
module N; def qux = :n_qux; end
module Und; undef_method :baz rescue nil; end

def call_bar(o) = o.bar   # one site, many receivers

# 1. fresh object: nothing cached on its singleton
a = Foo.new
p a.extend(M).bar, call_bar(a)

# 2. the singleton already answered bar (site + vm caches), then extend overrides it
b = Foo.new
b.singleton_class
p call_bar(b), b.bar
b.extend(M)
p call_bar(b), b.bar

# 3. respond_to? / method_missing answered before the extend
c = Foo.new
c.singleton_class
p c.respond_to?(:nope), (c.nope rescue :nomethod), c.respond_to?(:qux)
c.extend(M)
p c.respond_to?(:nope), c.nope
c.extend(N)
p c.respond_to?(:qux), c.qux

# 4. a site that saw only other receivers, then an extended one
sites = [Foo.new, Foo.new, Foo.new]
p sites.map { call_bar(_1) }
sites[1].extend(M)
p sites.map { call_bar(_1) }

# 5. method / instance_method objects and ancestors
d = Foo.new
m0 = d.method(:bar)
d.extend(M)
p m0.call, d.method(:bar).call, d.method(:bar).owner, d.singleton_class.ancestors[1, 2]

# 6. a module that undefines (tombstone) a name the object resolved
e = Foo.new
e.singleton_class
p e.baz
Und.send(:undef_method, :baz) rescue nil
class Foo; end
p (e.extend(Und); e.respond_to?(:baz)), (e.baz rescue :undefined)

# 7. extend in a loop: each object gets its own module's answer
mods = (1..5).map { |i| Module.new { define_method(:bar) { i } } }
objs = mods.map { |mm| Foo.new.extend(mm) }
p objs.map { call_bar(_1) }, objs.map(&:baz)

# 8. send / new defined by the module
s = Foo.new
s.singleton_class
p s.send(:bar)
s.extend(Module.new { def send(*) = :own_send })
p s.send(:bar)

# 9. the singleton's MRO was built (and cached) before the extend
f = Foo.new
f.singleton_class.ancestors
f.singleton_class.instance_method(:bar)
p f.bar
f.extend(N, M)
p f.singleton_class.ancestors[1, 3], f.bar, f.qux, f.singleton_class.include?(M), f.is_a?(N)

# 10. class variables reached through the extended module
module CV; @@cv = :from_cv; def cv = @@cv; end
g = Foo.new
g.singleton_class
p((g.cv rescue :nomethod))
g.extend(CV)
p g.cv

# 11. Builder::XmlMarkup's cache_method_call: method_missing defines the name on the singleton, then calls it
class Bld
  def method_missing(n, *a)
    singleton_class.define_method(n) { |*x| [n, *x] }
    __send__(n, *a)
  end
  def respond_to_missing?(*) = true
  def plain = :plain
end
bl = Bld.new
p bl.title(1), bl.title(2), bl.link, bl.plain, Bld.new.title(3), bl.singleton_methods.sort
def bl.plain = :own_plain
p bl.plain, Bld.new.plain, call_bar(Foo.new)
