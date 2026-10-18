# Adding a key while a Hash is being iterated raises (CRuby's iter_lev); updates/deletes, rehash, replace, compare_by_identity.
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message}"; end
h = {a: 1}
t(:each) { h.each { h[:c] = 3 } }
t(:each_key) { h.each_key { h[:c] = 3 } }
t(:each_value) { h.each_value { h[:c] = 3 } }
t(:each_pair1) { h.each_pair { |pr| h[:c] = 3 } }
t(:after) { h[:d] = 4; h }
t(:map) { h.map { h[:k1] = 1 } }
t(:any) { h.any? { h[:k3] = 1 } }
t(:count) { h.count { h[:k4] = 1 } }
t(:to_h) { h.to_h { |k, v| h[:k5] = 1; [k, v] } }
t(:min_by) { h.min_by { h[:k6] = 1 } }
t(:inject) { h.inject(0) { h[:k7] = 1 } }
t(:sum) { h.sum { h[:k8] = 1 } }
t(:each_with_object) { h.each_with_object([]) { h[:k9] = 1 } }
t(:each_with_index) { h.each_with_index { h[:k10] = 1 } }
t(:delete_if) { h.delete_if { h[:k11] = 1 } }
t(:keep_if_upd) { h.keep_if { |k, v| h[k] = v + 1; true } }
t(:reject_bang) { h.reject! { h[:k12] = 1 } }
t(:transform_keys_b) { h.transform_keys! { |k| :"#{k}2" } }
t(:transform_values_b) { h.transform_values! { |v| h[:a2] = 9; v } }
t(:update_blk) { h.update(x: 1) { 0 } }
t(:nested) { h.each { h.each { } ; h[:n] = 1 } }
t(:after2) { h[:f] = 1; h }
t(:break) { h.each { break 5 } }
t(:throw) { catch(:x) { h.each { throw :x, 7 } } }
class SH < Hash; end
s = SH[a: 1]
t(:sub) { s.each { s[:b] = 1 } }
t(:replace) { h.each { h.replace({}) } }
t(:replace_self) { h.each { h.replace(h) } }
t(:clear) { h.each { h.clear }; h }
