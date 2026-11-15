# == / != / === on immediates, `self.m` of private / protected methods, keywords out of declared order,
# Integer x Float comparisons
def show(tag)
  r = begin
    yield
  rescue Exception => e
    [e.class, e.message[0, 60]]
  end
  p [tag, r]
end

# --- immediates
vals = [:a, :b, nil, true, false, 1, 1.0, "a", [:a], Object, 2**70]
def eq(a, b) = a == b
def ne(a, b) = a != b
def ceq(a, b)
  case b
  when a then true
  else false
  end
end
[:a, nil, true, false].each do |l|
  show([:eq, l]) { vals.map { |r| eq(l, r) } }
  show([:ne, l]) { vals.map { |r| ne(l, r) } }
  show([:case, l]) { vals.map { |r| ceq(l, r) } }
end
show(:mixed_site) { [eq(1, :a), eq("a", :a), eq(:a, "a"), eq(1.0, nil), eq(nil, nil), ne(:a, :a), ne(nil, false)] }
def tok(t)
  case t
  when :FRAGMENT, :QUERY then 1
  when :EXTEND then 2
  when nil then 3
  when true then 4
  else 5
  end
end
show(:when_syms) { [:QUERY, :EXTEND, :x, nil, true, false, "QUERY", 1].map { |t| tok(t) } }
o = Object.new
def o.==(x) = :mine
show(:obj_rhs) { [eq(:a, o), eq(nil, o), ne(:a, o), eq(o, :a), ceq(:a, o)] }

# --- self.m
class V
  def initialize(n) = @n = n
  def pub = self.priv + self.prot + self.priv2(1)
  def other(x) = x.prot
  def other_priv(x) = x.priv
  def set = (self.w = 5; @w)
  def chain = self.priv_blk { |v| v * 2 }
  def mm = self.nope(1)
  def site(o) = o.priv
  def self_site = self.poly
  def poly = 1
  private
  def priv = @n
  def priv2(a) = a + @n
  def priv_blk = yield(@n)
  attr_writer :w
  protected
  def prot = @n * 10
end
class W < V
  private def poly = 2
end
a = V.new(1); b = V.new(2); w = W.new(3)
show(:self_priv) { [a.pub, b.pub, a.pub, w.pub] }
show(:prot_other) { [a.other(b), b.other(a), a.other(w)] }
show(:priv_other) { a.other_priv(b) }
show(:priv_other_self) { a.site(b) }
show(:priv_outside) { a.priv }
show(:prot_outside) { a.prot }
show(:setter) { [a.set, w.set] }
show(:blk) { [a.chain, w.chain] }
show(:mm) { a.mm }
show(:poly_self) { [a.self_site, w.self_site, a.self_site, w.self_site] }
class V
  public :priv
  private :pub
  def pub2 = self.pub
end
show(:after_vis_change) { [a.pub2, a.priv, (a.pub rescue :nope)] }
class V
  def method_missing(n, *args) = [:mm, n, args]
  def respond_to_missing?(*) = true
  def call_gone = self.gone(1, 2)
end
show(:mm2) { [a.call_gone, a.nope] }
m = Module.new do
  def self.go = self.hidden
  def self.hidden = :h
  private_class_method :hidden
end
show(:mod_self) { m.go }
show(:main_self) { self.then { 1 } }
def top_priv = :tp
show(:top) { self.top_priv }

# --- keywords out of declared order
def kw(a:, b: 2, c: a + b, d: nil) = [a, b, c, d]
def kwr(a: 1, b: 2, **r) = [a, b, r]
def kwp(x, y = 9, a: 1, b: y + 1, c: 3) = [x, y, a, b, c]
5.times do |i|
  show([:kw, i]) do
    [kw(a: 1, b: 2, c: 3, d: 4), kw(d: 4, c: 3, b: 2, a: 1), kw(c: 3, a: 1), kw(d: 0, a: i), kw(b: 5, a: i, d: 7),
     kw(d: 4, c: 3, b: 2, a: i), kw(a: i)]
  end
end
show(:kw_missing) { kw(d: 1, b: 2) }
show(:kw_missing2) { kw(c: 3, b: 1) }
show(:kw_unknown) { kw(d: 1, a: 2, z: 3) }
show(:kw_unknown2) { kw(z: 3, a: 2) }
show(:kw_after_err) { [kw(d: 4, c: 3, b: 2, a: 1), kw(c: 3, a: 1)] }
show(:kw_splat) { h = { d: 4, a: 1 }; [kw(**h), kw(b: 0, **h)] }
show(:kwr) { [kwr(b: 1, a: 2), kwr(z: 0, b: 1), kwr(b: 1, z: 0, a: 3), kwr(b: 1, a: 2)] }
show(:kwp) { [kwp(1, c: 0, a: 5), kwp(1, 2, b: 7, a: 5), kwp(1, c: 0, a: 5), kwp(1, a: 5, c: 0)] }
class K
  def initialize(name: nil, arguments: [], directives: [], selections: [], field_alias: nil, pos: nil, filename: nil, source: nil, line: nil, col: nil)
    @v = [name, arguments, directives, selections, field_alias, pos, filename, source, line, col]
  end
  attr_reader :v
  def self.from_a(filename, line, col, field_alias, name, arguments, directives, selections)
    new(filename: filename, line: line, col: col, field_alias: field_alias, name: name, arguments: arguments, directives: directives, selections: selections)
  end
end
show(:new_kw) { 3.times.map { |i| K.from_a("f", i, 2, nil, "n", [1], [2], [3]).v } + [K.new(pos: 1, name: "x").v, K.new(col: 1, line: 2, pos: 3).v] }

# --- Integer x Float
fl = [0.0, -0.0, 1.5, -1.5, 2.0**53, 2.0**53 + 2, Float::INFINITY, -Float::INFINITY, Float::NAN, 9007199254740993.0]
ints = [0, 1, -1, 2, 2**53, 2**53 + 1, -(2**53) - 1, 2**62 - 1, 2**64]
def gt(a, b) = a > b
def ge(a, b) = a >= b
def lt(a, b) = a < b
def le(a, b) = a <= b
ints.each do |i|
  show([:int_flo, i]) { fl.map { |f| [gt(i, f), ge(i, f), lt(i, f), le(i, f)].map { |x| x ? 1 : 0 }.join } }
  show([:flo_int, i]) { fl.map { |f| [gt(f, i), ge(f, i), lt(f, i), le(f, i)].map { |x| x ? 1 : 0 }.join } }
end
show(:cmp_other) { [gt(1, 2), gt(2.5, 1.5), gt("b", "a"), (gt(1, "a") rescue :err), (gt(1.0, nil) rescue :err), gt(3r, 2.5), gt(2, 1.5r)] }
cnt = 0
max = Float::INFINITY
1000.times { |i| cnt += 1 if i > max; cnt += 2 if i < max }
show(:loop) { cnt }

# --- the operators reopened (last: these stay redefined)
class Symbol
  def ==(o) = :sym_eq
end
show(:sym_redef) { [eq(:a, :b), eq(:a, :a), eq(nil, :a), ne(:a, :b)] }
class NilClass
  def ===(o) = :nil_eqq
end
show(:nil_eqq) { [ceq(nil, 1), ceq(:a, :a), tok(nil), tok(:QUERY)] }
class Integer
  def >(o) = :int_gt
end
show(:int_redef) { [gt(1, 2.0), gt(1, 2), gt(2.0, 1), lt(1, 2.0)] }
