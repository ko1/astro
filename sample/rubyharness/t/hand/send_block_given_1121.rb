# send(:block_given?) / method(:block_given?).call see the enclosing method's block (CRuby: the Ruby-level caller)
def m = send(:block_given?)
def n = method(:block_given?).call
def o = __send__(:block_given?)
def i = send(:iterator?)
def blk = [1].map { send(:block_given?) }
def sy = self.send(:block_given?)
def dm = send(:block_given?) ? yield : :none
define_method(:dmeth) { send(:block_given?) }
p [m {}, m, n {}, n, o {}, o, i {}, blk {}, blk, sy {}, dm { 7 }, dm, dmeth {}]
p((public_send(:block_given?) rescue $!.class))
def n = method(:block_given?).call; def n2 = method(:block_given?).to_proc.call; def n3; mm = method(:block_given?); mm.(); end
def n4 = method(:block_given?).unbind.bind_call(self); def e = [1].each { return send(:block_given?) }
p [n {}, n2 {}, n3 {}, n4 {}, n, n4, e {}, e]
