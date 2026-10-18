# test_hash: freeze/reshape inside select!/delete_if/transform_values!/update, break out of delete_if, rehash with a self key,
# select/reject copy the table (no re-hash), eql? with to_hash, fetch ellipsis, flatten arity, recursive Struct#hash.
def t(tag); r = yield; puts "#{tag}: #{r.inspect[0, 200]}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message[0, 200]}"; end
t(:tvb_frozen) { x = (1..10).to_h { [_1, _1] }; begin; x.transform_values! { |v| x.freeze if v == 2; v.succ }; rescue FrozenError => e; [e.class, x]; end }
t(:tvb_rehash) { x = (1..1337).to_h { [_1, _1] }; x.transform_values! { |v| x.rehash if v == 1337; v * 2 }; 0 }
t(:upd_frozen) { h = (:a..:j).each_with_index.to_h; begin; h.update({a: 10, b: 20}) { |key, v1, v2| key == :b && h.freeze; v2 }; rescue FrozenError => e; [e.class, h]; end }
t(:upd_rehash) { a = {}; (1..1337).each { |k| a[k] = k }; a.update({1=>1338}) { |k, o, n| a.rehash }; 0 }
t(:flatten_nil) { {1=>[2]}.flatten(nil) }
t(:flatten_arity) { {1=>[2]}.flatten(1, 2) }
t(:init_copy) { h = {1=>2}; h.instance_eval { initialize_copy({}) }; h }
t(:eql) { o = Object.new; def o.to_hash; {}; end; def o.eql?(x); true; end; {}.eql?(o) }
t(:eq) { o = Object.new; def o.to_hash; {}; end; def o.==(x); true; end; {} == o }
t(:recursive_key) { h = {}; h[h] = :foo; h.rehash; h[h] }
t(:fetch_long) { h = {}; begin; h.fetch('gumby' * 20); rescue KeyError => e; [e.message, e.receiver.equal?(h), e.key]; end }
t(:rec_struct) { s = Struct.new(:x) { def hash; [x, ""].hash; end }; a = s.new; b = s.new; a.x = b; b.x = a; a.hash.class }
h = {1=>1, 2=>2, 3=>3, 4=>4}; h.delete_if { |k, v| break if k == 3; k == 1 }; p h, h.size
h = {1=>1, 2=>2, 3=>3, 4=>4}; begin; h.select! { |k, v| raise "x" if k == 3; k != 1 }; rescue; end; p h
h = {1=>2,3=>4,5=>6}; begin; h.keep_if { h.freeze; false }; rescue => e; p e.class; end; p h
base = {1=>1, 2=>2, 3=>3, 4=>4}; h = base.dup; n = 0; h.delete_if { |*a| n += 1; h.shift; true }; p n, h
h = {1=>1, 2=>2, 3=>3}; h.delete_if { |k, v| h.delete(k); false }; p h
h = {1=>1, 2=>2, 3=>3}; h.select! { |k, v| h.delete(3) if k == 1; true }; p h
h = (1..100).to_h { [_1, _1] }; p h.delete_if { |k, v| k.odd? }.size, h[50], h[51], h.keys.first(3)
obj = Object.new; class << obj; attr_accessor :hc; def hash; @hc += 1; super; end; end; obj.hc = 0
h = {obj => 42}; h.select { true }; h.reject { false }; p obj.hc
h = {a: 1, b: 2, c: 3}; p h.select { |k, v| h[:z] = 1 if k == :a; v > 1 }, h
h = {a: 1, b: 2}.compare_by_identity; r = h.reject { |k, v| v == 1 }; p r, r.compare_by_identity?
h = Hash.new(5); h[:a] = 1; r = h.select { true }; p r[:zz], r.class
class SH < Hash; end; p SH[a: 1].select { true }.class
p({a: 1}.reject.inspect, {a: 1}.select.inspect)
h = (1..100).to_h { [_1.to_s, _1] }; r = h.select { |k, v| v.even? }; p r.size, r["50"], r["51"], r.keys.first(2)
h = {a: 1, b: 2}; r = h.select { |k| k == :a }; p r
x = {1=>2}; p x.select { break 9 }
a = [1]; b = [2]; h = {a => :x, b => :y}; b[0] = 1; h.rehash; p h, h.size, h[[1]]
h = (1..40).map { [[_1], _1] }.to_h; h.keys.each { _1[0] = _1[0] % 7 }; h.rehash; p h.size, h[[3]], h.keys.first(3)
h = {}.compare_by_identity; k = "a"; h[k] = 1; h["a".dup] = 2; h.rehash; p h.size, h[k]
h = {1.0 => 1, 2 => 2}; h.rehash; p h[1.0], h[2]
o = Object.new; def o.hash; raise "boom"; end; h = {1 => 2}; begin; h[o] = 3; rescue => e; p e.message; end; p h
