# EXPERIMENT AREFSTR / UNCHILLQ / INTERPCPY / JOINENC / EVALAOT (2026-11-14): the paths etanni / erubi templates take.

# --- recv["lit"]: a plain Hash is asked with the shared literal, everything else gets a fresh String
h = { "name" => 1, "other" => 2 }
p h["name"], h["none"], h["other"]
hd = Hash.new(7); p hd["x"]
keys = []
hp = Hash.new { |hh, k| keys << [k, k.frozen?, k.equal?(keys.dig(0, 0))]; k.dup << "!" }
p hp["k"], hp["k"], keys
hi = {}.compare_by_identity
lit = "id"
hi[lit] = :same
p hi["id"], hi[lit]
class HSub < Hash; def [](k) = [:sub, k, k.frozen?]; end
p HSub.new["q"]
class Rec; def [](k) = [k.frozen?, (k << "z")]; end
r = Rec.new
2.times { p r["abc"] }
s = "hello world"
p s["lo w"], s["zz"]
p (begin; [1, 2]["x"]; rescue TypeError => e; e.class; end)
p (begin; nil["x"]; rescue NoMethodError => e; e.class; end)
m = "abc".method(:include?)
p m["b"], m["z"]
def aref_loop(o, n) = n.times.map { o["key"] }
p aref_loop({ "key" => :v }, 2), aref_loop(Hash.new { |_, k| k.upcase }, 2), aref_loop("a key b", 2), aref_loop({ "key" => :w }, 1)
big = (0...40).to_h { |i| ["k#{i}", i] }
p big["k0"], big["k39"], big["k40"]
hn = { "a\0b" => 1, "a\0c" => 2 }
p hn["a\0b"], hn["a\0c"], hn["a"]
class Hash; alias __orig_aref []; def [](k) = [:redef, k, k.frozen?]; end
p h["name"]
class Hash; alias [] __orig_aref; end
p h["name"]

# --- a chilled literal mutated (no warning by default; with -W:deprecated tested by the gate separately)
def chomped = "abc\n".chomp!
p chomped, chomped.frozen?
t = "lit"; t << "x"; p t, t.frozen?
out = []
3.times { |i| out << <<EOS.chomp!
line #{i}
EOS
}
p out

# --- interpolation steps
a = "é"; b = "x".encode("UTF-16LE"); c8 = "\xff".b; us = "us".force_encoding("US-ASCII")
p "#{a}#{a}", "a#{a}b#{1}c#{:s}d#{nil}e#{1.5}".encoding, "#{us}#{us}".encoding, "#{us}#{a}".encoding, "#{us}#{c8}".encoding
p (begin; "#{a}#{c8}"; rescue => e; e.class; end), (begin; "x#{b}"; rescue => e; e.class; end)
long = "0123456789" * 30
p "#{long}#{long}#{long}".size, "a#{long}".size, "#{a}#{long}#{a}".bytesize
x = "p"; y = "#{x}#{x}#{x}"; y << "q"; p y, x

# --- join
p [a, a].join.encoding, [us, us].join.encoding, [us, a].join.encoding, [a, us].join("-").encoding, ["a", "b"].join(us).encoding
p ["a", "b"].join(a), [c8, c8].join.encoding, ["x"].join(b).encoding, [us].join.encoding, ["", ""].join(",").encoding
p (begin; [a, c8].join; rescue => e; e.class; end), (begin; [a, a].join(c8); rescue => e; e.class; end)
p [1, "a", :b, nil, [2, "c"]].join("/"), [b, b].join.encoding

# --- eval'd bodies (a template's Proc, a method, a class)
tpl = eval("Proc.new { |v| o = []; v.each { |e| o << \"<#{'#'}{e[\"n\"]}>\" }; o.join }", nil, "tpl.x")
p tpl.call([{ "n" => 1 }, { "n" => "two" }])
obj = Object.new; obj.instance_variable_set(:@v, { "specs" => [{ "name" => "g" }] })
p obj.instance_eval(&eval("Proc.new { @v[\"specs\"].map { |q| \"[#{'#'}{q[\"name\"]}]\" }.join ', ' }"))
loc = 41
eval("def ev_m(a) = a + 1; class EvK; def run(z) = [z, __method__]; end")
p ev_m(loc), EvK.new.run(3), eval("loc + 1"), eval("[1, 2].map { |q| q * loc }")
p eval("__FILE__", nil, "named.rb"), eval("__LINE__", nil, "named.rb", 77)
bl = eval("lambda { |q| raise ArgumentError, q }", nil, "boom.rb", 10)
p (begin; bl.call("m"); rescue => e; [e.message, e.backtrace[0][/boom\.rb:\d+/]]; end)

# --- `<<` across ASCII-compatible encodings (erubi's `_buf = ::String.new` is BINARY)
buf = ::String.new
buf << "abc"; p buf.encoding, buf
buf << us; p buf.encoding
buf << ""; p buf.encoding
buf << "é"; p buf.encoding, buf
buf << "x" << c8 rescue p $!.class
ub = +"u"; ub << "a".b; p ub.encoding; ub << us; p ub.encoding
ua = us.dup; ua << "a"; p ua.encoding; ua << "a".b; p ua.encoding; ua << "é"; p ua.encoding
bb = "\xff".b; bb << "a"; p bb.encoding, bb.bytesize
p (begin; bb << "é"; rescue => e; e.class; end)
sb = ::String.new; 300.times { sb << "0123456789" }; p sb.size, sb.encoding
ss = +"ab"; ss << ss; p ss
fz = "f".freeze
p (begin; fz << "a".b; rescue => e; e.class; end)
w = "wide".encode("UTF-16LE"); p (begin; +"a" << w; rescue => e; e.class; end)
e0 = ::String.new; e0 << w; p e0.encoding
