# Paths where a C function used its korb_value parameter after a call that can collect
# (codeql param_after_gc.ql, 2026-10-21).  Each one runs Ruby or allocates in between.

def try
  yield
rescue => e
  puts "#{e.class}: #{e.message[0, 70]}"
end

class NoCoerce
  def respond_to?(m, priv = false) = (GC.start; super)
  def coerce(x) = nil
  def inspect = "#<NoCoerce>"
end
try { Rational(1, 3) + NoCoerce.new }
try { 1.0 + NoCoerce.new }
try { 1 < NoCoerce.new }
try { Rational(1, 2) < NoCoerce.new }
p Complex(Float::INFINITY, 1) * Rational(0)
p Complex(1, Float::INFINITY) * Complex(0, Rational(0))

# nested destructuring with a rest inside an outer group
pr = proc { |((a, *b), c), d| [a, b, c, d] }
p pr.call([[[1, 2, 3], 4], 5])
p proc { |(x, (y, *z)), w| [x, y, z, w] }.call([[1, [2, 3, 4]], 5])

class TP; def initialize(s) = @s = s; def to_path = (GC.start; @s); end
p File.join(["a", TP.new("b")], [TP.new("c"), ["d", TP.new("e")]])

class TS; def respond_to?(m, priv = false) = (GC.start; m == :to_str); def to_str = 42; end
try { "abc".match(TS.new) }
try { "abc".sub(TS.new, "x") }
class TI; def respond_to?(m, priv = false) = (GC.start; m == :to_int); def to_int = "x"; end
try { "abcdef"[TI.new] }
try { "abcdef"[1, TI.new] }
try { [1, 2, 3][TI.new] }
class TI2; def to_int = (GC.start; 1); end
p "abcdef"[TI2.new, TI2.new]

class TN; def to_str = (GC.start; "Pt"); end
s = Struct.new(TN.new, :x)
p s, s.new(1)

$VERBOSE = true
module Warning; def self.warn(m, **) = (GC.start; $stderr.print("")); end
o = Object.new
p o.instance_eval("x = 1; if x = 2; end; self.equal?(o) ? :self : :other")
$VERBOSE = false

enc = Object.new; def enc.to_str = (GC.start; "UTF-8")
bad = Object.new; def bad.to_s = "UTF-8"
File.write("pgc_tmp.txt", "hi")
p File.read("pgc_tmp.txt", encoding: enc), File.read("pgc_tmp.txt", encoding: enc).encoding
try { File.read("pgc_tmp.txt", encoding: bad) }
try { File.read("pgc_tmp.txt", encoding: :utf8) }
File.delete("pgc_tmp.txt")

class PI; def respond_to?(m, priv = false) = (GC.start; m == :to_int); def to_int = 65; end
p [PI.new].pack("C"), [PI.new].pack("r") rescue p $!
try { {a: 1}.fetch([1, "two", :three]) }
try { 1.5.round(half: "b" * 3) }
try { 1.5.round(half: :bad) }
