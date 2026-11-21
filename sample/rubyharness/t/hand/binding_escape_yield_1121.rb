# a binding that outlives its method keeps the block: eval("yield") / block_given? / defined?(yield) through it (CRuby)
def m = binding
b = m { 5 }
p b.eval("yield"), b.eval("block_given?"), b.eval("defined?(yield)")
b2 = m
p b2.eval("block_given?"), (b2.eval("yield") rescue $!.class)
def m3(x) = [1].map { binding }.first
b3 = m3(2) { |v| v * 10 }
p b3.eval("yield 4"), b3.eval("x")
def m4 = proc { binding }.call
p m4 { :p4 }.eval("yield")
def m5; bb = binding; yield; bb; end
p m5 { :y5 }.eval("yield")
def m6(&blk) = binding
p m6 { :b6 }.eval("blk.call + yield.to_s") rescue p $!
