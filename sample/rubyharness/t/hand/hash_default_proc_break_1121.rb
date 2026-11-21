def try = (yield rescue [$!.class, ($!.reason rescue nil)])
h3 = Hash.new { |hh, k| break 42 }
p try { h3[:z] }
p try { h3.fetch(:z) { 1 } }
p try { h3.default(1) }
class SH < Hash; end
s = SH.new { break 7 }
p try { s[:q] }
pr = proc { |hh, k| k.to_s }
h4 = Hash.new(&pr); p h4[:a]
h5 = Hash.new { |hh, k| next k * 2 }; p h5[3]
def mk_h = Hash.new { |hh, k| return 9 }
p try { mk_h[:x] }
