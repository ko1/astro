# 凍ったクラス / オブジェクトを clone した複製の特異クラスも凍る（CRuby rb_freeze_singleton_class、test_class の test_singleton_class_of_frozen_class_is_frozen）
c = Class.new.freeze
p c.singleton_class.frozen?
o = Object.new.freeze
p o.singleton_class.frozen?
s = "x".freeze
p s.singleton_class.frozen? rescue p $!
c2 = Class.new; sc = c2.singleton_class; c2.freeze; p sc.frozen?
o2 = Object.new; sc2 = o2.singleton_class; o2.freeze; p sc2.frozen?
copy = Class.new.freeze.clone
p copy.frozen?, copy.singleton_class.frozen?
begin; copy.instance_variable_set(:@a, 1); rescue => e; p e.class; end
d = Class.new.freeze.dup
p d.frozen?, d.singleton_class.frozen?
o = Object.new.freeze.clone
p o.frozen?, o.singleton_class.frozen?
k = Class.new; def k.hi = 1; k.freeze; kc = k.clone; p kc.hi, kc.singleton_class.frozen?, kc.clone(freeze: false).singleton_class.frozen?
