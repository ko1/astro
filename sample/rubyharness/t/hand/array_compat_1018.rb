# Array / Range compatibility (2026-10-18): Integer#sum past a Fixnum (Array, Range in closed form), rb_ary_sum's
# exact-then-Kahan order, frozen-in-block checks (select!/keep_if/sort!/uniq!), rb_check_arity on variadic
# methods, shuffle/sample keywords and arrays shrunk by #rand, rb_cmpint for <=> results, join encodings.
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message}"; end
# --- sum.rb
FM = 2**62 - 1
p Array.new(2, FM).sum, [FM, FM].sum, [1, FM].sum, (2*FM), [2**61, 2**61, 2**61, 2**61].sum
p Array.new(2, -2**62).sum, [FM, 1].sum
p [FM, FM].inject(:+), [3, 5r].sum
p (FM..FM+1).sum, ((2**62-2)..(2**62-1)).sum, {a: FM, b: FM}.sum { |k, v| v }, Set[FM, FM - 1].sum, [FM, FM].each.sum, [FM, FM].sum { _1 }
p [FM, 1, -FM, -1].sum, ([FM + 1, -1] * 10).sum, Array.new(2, -2**62).sum, [FM, 0.5].sum, [FM, 1, 2r].sum

# --- sum2.rb
p [].sum, [3].sum, [3, 5r].sum, [3, 5, 7.0].sum, [3, 5r, 7.0].sum, [3, 5r, 1i].sum, [3, 5r, 7.0, 1i].sum
FM = 2**62 - 1
p Array.new(2, FM).sum, Array.new(2, FM + 1).sum, Array.new(10, FM).sum, ([FM, 1, -FM, -1] * 10).sum, ([FM + 1, -1] * 10).sum
p [].sum(0.0), [3].sum(0.0), [3, 5].sum(0.0), [3, 5r].sum(0.0), [1.0, 2r].sum, [0.1] * 10 == nil, ([0.1] * 10).sum, ([0.1] * 10).sum(1r)
large = 100000000; small = 1e-9; small /= 10 until (large + small) == large
p [large, *[small] * 10].sum, [large / 1r, *[small] * 10].sum, [small, large / 1r, *[small] * 10].sum
p [1, Float::INFINITY, -Float::INFINITY].sum, [Float::NAN, 1.0].sum, [1.0, "a"].sum("") rescue p $!
p ["a", "b"].sum(""), [[1], [2]].sum([]), [1, 2.5, Object.new].sum rescue p $!.class
p [2**70, 1].sum, [1, 2**70, 1.5].sum, [1r/3, 1r/3, 1r/3].sum, [0.1, 0.2, 0.3].sum

# --- afz.rb
t(:keep_if) { a = [1, 2, 3, 42]; a.keep_if { a.freeze; false } }
t(:keep_if2) { a = [1, 2, 3, 42]; begin; a.keep_if { |x| a.freeze if x == 2; x != 1 }; rescue => e; [e.class, a]; end }
t(:select) { a = [1, 2, 3]; a.select! { a.freeze; true } }
t(:reject) { a = [1, 2, 3]; a.reject! { a.freeze; true } }
t(:delete_if) { a = [1, 2, 3]; a.delete_if { a.freeze; false } }
t(:uniq) { a = [1, 2]; a.uniq! { a.freeze; 1 } }
t(:sort) { a = [4, 3, 2, 1]; a.sort! { |m, n| a.replace([9, 8, 7]); m <=> n }; a }
t(:sort_frz) { a = [1, 2, 3, 4, 5]; c = 0; a.sort! { |x, y| a.freeze if (c += 1) == 3; y <=> x } }
t(:sum) { [2**62 - 1, 1].sum }
t(:rsum) { ((2**62 - 2)..(2**62 - 1)).sum }
t(:sumbig) { (1..10**12).sum }

# --- aar.rb
a = [1, 2, 3]
t(:aref) { [][0, 0, 0] }
t(:slice) { [1].slice(0, 0, 0) }
t(:slice!) { [1].slice!(0, 0, 0) }
t(:aset) { x = [0]; x[0, 0, 0] = 0 }
t(:aset1) { x = [0]; x.send(:[]=, 0) }
t(:first) { [].to_enum.first(-1) }
t(:fill) { [].fill(0, 1, 2**62) }
t(:fill2) { [].fill(0, 1, 2**64) }
t(:rotate) { a.rotate(1, 1) }
t(:rotate!) { a.dup.rotate!(1, 1) }
t(:flatten!) { a.dup.flatten!(1, 2) }
t(:flatten) { a.flatten(1, 2) }
t(:count) { a.count(0, 1) }
t(:shuffle) { [1, 2, 3].shuffle(1, random: Random.new) }
t(:shuffle!) { [1, 2, 3].shuffle!(1) }
t(:sample) { [1, 2].sample(1, 2, random: nil) }
t(:sample_kw) { [1, 2].sample(xawqij: "a") }
t(:sample_nil) { [1, 2].sample(random: nil) }
t(:shuffle_kw) { [1, 2].shuffle(xawqij: "a") }
t(:product) { a = (0..100).to_a; a.product(a, a, a, a, a, a, a, a, a, a) { break }; :ok }
t(:bsearch) { [1, 2].bsearch { Object.new } }

# --- cmpi.rb
o = Object.new; ar = [o, o]
o.define_singleton_method(:>) { |_| ar.freeze; true }
o.define_singleton_method(:<=>) { |x| o }
t(:sort_nonnum) { ar.sort! }
w = Object.new; def w.<=>(x) = 2**70
t(:sort_big) { [w, w, w].sort.size }
r = Struct.new(:v) { def <=>(o) = Rational(v - o.v, 1) }
t(:sort_rat) { [r.new(3), r.new(1), r.new(2)].sort.map(&:v) }
t(:max_rat) { [r.new(3), r.new(1), r.new(2)].max.v }

# --- join.rb
t(:nested_empty) { [[]].join }
t(:ints) { [1, 2].join }
t(:ints_sep) { [1, 2].join("-") }
t(:sym) { [:a, :b].join }
t(:utf) { ["café", 1].join }
t(:a16) { ["a".dup.force_encoding("UTF-8"), "b".encode("UTF-16LE")].join(" ") }
t(:a16b) { ["b".encode("UTF-16LE"), "c".encode("UTF-16LE")].join }
t(:a16sep) { ["b".encode("UTF-16LE"), "c".encode("UTF-16LE")].join(" ") }
t(:rec) { a = []; a << a; a.join }
t(:rec2) { o = Object.new; def o.to_ary = [self]; [o].join }
t(:deep) { [1, [2, [3, 4], 5]].join }
t(:sjis) { s = "日本".encode("Shift_JIS"); [s, s].join("/".encode("Shift_JIS")).encoding }
t(:bad) { bad = "\xff\xfe".dup.force_encoding("UTF-8"); r = [bad, bad].join(" "); [r.b, r.valid_encoding?] }
t(:empty_first) { ["", "é".encode("ISO-8859-1")].join.encoding }
t(:ascii_then) { ["a", "é".encode("ISO-8859-1"), "ü"].join } 
t(:e1) { ["a"].join.encoding }
t(:e2) { [1, "a"].join.encoding }
t(:e3) { ["a", 1].join.encoding }
t(:e4) { [[], "a"].join.encoding }
t(:e5) { [nil, "é"].join }
t(:e6) { [1, "é"].join }
t(:e7) { [:"é", "a"].join }
