# ObjectSpace::WeakKeyMap: keys compared by eql?, held weakly (dropped keys are collected), values strong while the key lives
w = ObjectSpace::WeakKeyMap.new
k = "a" + "b"
w[k] = 1
p w[k], w["ab"], w.key?("ab"), w.getkey("ab").equal?(k), w.inspect.sub(/0x\h+/, "X")
w["ab"] = 2; p w[k]
p w.delete("ab"), w["ab"], w.delete("zz") { |x| [:nf, x] }
def tt = (yield rescue $!.class)
p tt { w[1] = 2 }, w[1], w.key?(nil)
x = Object.new; w[x] = :obj; p w[x], w.getkey(x).equal?(x)
w.clear; p w.inspect.sub(/0x\h+/, "X")
# weak: many dropped keys are collected
w2 = ObjectSpace::WeakKeyMap.new
keep = []
1000.times { |i| s = "k#{i}"; w2[s] = i; keep << s if i < 10 }
GC.start; GC.start
n = w2.inspect[/size=(\d+)/, 1].to_i
p n < 1000, n >= 10, keep.all? { |s| w2[s] == s[1..].to_i }
