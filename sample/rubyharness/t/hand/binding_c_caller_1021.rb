# Kernel#binding called by a C method has no Ruby frame to bind (RuntimeError); a Proc that CRuby makes in C
# (Hash#to_proc, Proc#curry's) has no source_location and no binding; p prints a Binding as #<Binding:0x…>;
# a NoMethodError on the top-level self says "main".
define_singleton_method :bfc, method(:binding).to_proc >> ->(b) { b }
p((bfc rescue $!))
m = method(:binding)
p((m.call rescue $!))
p((m.to_proc.call rescue $!))
def f = binding
p f.class, [1].map { binding }.size, 1.instance_eval { binding }.receiver
p({}.to_proc.source_location, proc {}.curry.source_location, proc {}.source_location)
p(({}.to_proc.binding rescue $!))
p((proc {}.curry.binding rescue $!))
puts({}.to_proc.inspect.sub(/0x\h+/, "X"), proc {}.curry.inspect.sub(/0x\h+/, "X"))
puts [binding].inspect.sub(/0x\h+/, "X")
p((public_send(:puts) rescue $!))
p((self.foo rescue $!))
o = self
p((o.bar rescue $!))
