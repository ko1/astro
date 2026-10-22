# print to a reassigned $stdout with a String $, / $\: each separator goes to #write as the object itself
# (rb_io_write(out, rb_output_fs)).  koruby passed a raw pointer into the separator's bytes to a call that allocates,
# so a moving collection there copied freed memory (GC STRESS SEGV in puts_print_redirected_write_1020).
$VERBOSE = nil
got = []
out = Object.new
out.define_singleton_method(:write) { |*a| got << a.map { |x| [x.class, x.to_s] }; a.sum { _1.to_s.size } }
o = $stdout
$stdout = out
200.times do |i|
  $, = "sep#{i}" * 3
  $\ = "end#{i}" * 2
  print "a", i, nil
end
$, = nil; $\ = nil
$stdout = o
p got.size, got.first(4), got.last(4)
sep = +"--"
$, = sep
$stdout = out; got.clear
print "x", "y"
$stdout = o; $, = nil
p got
