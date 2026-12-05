# Run by hand with the rbtree gem built for koruby (trials/2026-09-19-gem-dropin/build_kompat_exts.sh rbtree-0.4.7):
#   koruby -I<gem>/lib cext/test/rbtree_probe.rb  vs  ruby -I<gem>/lib cext/test/rbtree_probe.rb
# rbtree gem (C extension) under koruby's compatibility layer: FL_USER flags (default proc), rb_exec_recursive
# (inspect / == of a tree that contains itself), rb_ary_resize, rb_proc_lambda_p.
require "rbtree"
t = RBTree.new
t[3] = :c; t[1] = :a; t[2] = :b
p t.to_a, t.first, t.last, t.lower_bound(2), t.upper_bound(2)
p t.bound(1, 2).to_a
d = RBTree.new { |h, k| h[k] = k * 10 }
p d[5], d.to_a, d.default_proc.lambda?
e = RBTree.new(:dflt)
p e[9], e.default
begin
  RBTree.new(&->(a, b, c) {})
rescue => ex
  p ex.class
end
r = RBTree.new
r[:self] = r
p r.inspect, r == r
m = MultiRBTree.new
m[1] = :x; m[1] = :y; m[0] = :z
p m.to_a, m.count
p Marshal.load(Marshal.dump(t)).to_a
f = RBTree.new; f[1] = 1; f.freeze
p f.frozen?
begin; f[2] = 2; rescue => ex; p ex.class; end
p t.readjust { |a, b| b <=> a }.to_a
