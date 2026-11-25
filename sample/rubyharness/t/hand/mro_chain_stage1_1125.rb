# MRO の iclass 鎖 段 1（観察のみ）の GC 安全: include / prepend / extend / dup / clone を大量に回しても ancestors が CRuby と同じで落ちない（11/25）
def nm(k, h) = k.ancestors.take_while { _1 != Object }.map { h[_1] || :K }
r = []
200.times do |i|
  a = Module.new; b = Module.new; c = Module.new; d = Module.new
  b.include a
  k = Class.new
  k.include b
  b.include c            # later include into an included module
  k.prepend d
  k2 = Class.new(k) { include a }
  k3 = k2.dup
  k4 = k2.clone
  o = Object.new
  o.extend(b)
  o.extend(d)
  sc = o.singleton_class.clone rescue nil
  r << [nm(k, {a=>:a, b=>:b, c=>:c, d=>:d}), nm(k2, {a=>:a, b=>:b, c=>:c, d=>:d}), nm(k3, {a=>:a, b=>:b, c=>:c, d=>:d}).size == nm(k2, {a=>:a, b=>:b, c=>:c, d=>:d}).size,
        nm(k4, {a=>:a, b=>:b, c=>:c, d=>:d}), o.singleton_class.ancestors.first(3).size]
  GC.start if i % 50 == 0
end
p r.uniq
p r.size
m1 = Module.new; m2 = Module.new
10_000.times { Class.new { include m1; include m2; prepend m1 } }
p :done
