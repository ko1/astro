# The reason a single pattern (=> or a one-clause case/in) failed, appended to NoMatchingPatternError as CRuby does;
# a multi-clause case/in names none (not even a missing key).  deconstruct_keys gets nil for {} and {**nil}, [] for {**}.
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message.gsub(/0x\h+/, "XX")}"; end
t(:v) { 0 => 1 }
t(:multi) { case 0; in 1 then 1; in 2 then 2; end }
t(:multi_len) { case [1]; in [] then 1; in [1, 2] then 2; end }
t(:ary_const) { [] => Hash[] }
t(:no_dc) { 0 => [] }
t(:len) { [0] => [] }
t(:rest) { [] => [_, *] }
t(:elem) { [0, 0] => [0, 1] }
t(:post) { [0, 0] => [*, 0, 1] }
t(:find_const) { [] => Hash[*, _, *] }
t(:find_dc) { 0 => [*, _, *] }
t(:find_len) { [] => [*, _, *] }
t(:find_nm) { [0] => [*, 1, *] }
t(:hash_const) { {} => Array[a:] }
t(:no_dk) { 0 => {a:} }
t(:key) { {a: 0} => {aa:} }
t(:hval) { {a: 0} => {a: 1} }
t(:hempty) { {a: 0} => {} }
t(:hrest) { [{a: 0}] => [{**nil}] }
t(:as) { case [0]; in [1] => _; end }
t(:alt) { 0 => 1 | 2 }
t(:guard) { case 0; in _ if false; end }
t(:guard2) { case 0; in _ unless true; end }
t(:pin) { x = 1; 0 => ^x }
t(:proc) { 0 => ->(v) { false } }
t(:range) { 0 => (1..2) }
t(:multi_key) { case({a: 0}); in {aa:} then 1; in {bb:} then 2; end }
o = Object.new; def o.deconstruct_keys(k) = (puts "keys: #{k.inspect}"; {a: 1})
t(:dk_nil) { case o; in {**nil}; end }
t(:dk_empty) { case o; in {}; end }
t(:dk_any) { case o; in {**}; end }
