# Proc: define_method's arity for |**|, a refined copy as a block
# (each(&pr)), two copies refined alike are ==.  Marshal: load from #getbyte + #read, marshal_dump returning its own
# class, an array changed while dumped, the payload's ivars copied by marshal_load, a Symbol's non-encoding ivar.
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message.sub(/0x\h+/, "XX")}"; end
class N
  def m0(&b) = b
  def m(&b) = [m0(&b), m0(&b)]
  def eq = (a, b = m {}; a == b)
end

o = Object.new
t(:dm_arity) { [proc {|**|}, proc {|x, *y, **|}, proc {|**k|}].map { |b| o.define_singleton_method(:fa, b); o.method(:fa).arity } }
module RM; refine(String) { def shout = upcase + "!" }; end
t(:refined_each) { r = []; rr = ->(s) { r << s.shout }.refined(RM); %w[p q].each(&rr); r }
t(:refined_eq) { pr = ->(s) { s.shout }; a = pr.refined(RM); b = pr.refined(RM); [a == b, pr == a, { pr => 1, a => 2 }[b]] }
src = Struct.new(:bytes, :used) do
  def initialize = super("\x04\x08[\x07".bytes, false)
  def getbyte = bytes.shift
  def read(_len, _buf = nil) = (used ? nil : (self.used = true; "0" * 64))
end
t(:load_getbyte) { Marshal.load(src.new) }
class SameDump; def marshal_dump = dup; end
t(:same_class) { Marshal.dump(SameDump.new) }
class Clr; def initialize(a) = @a = a; def _dump(_) = (@a.clear; "x"); def self._load(s) = new([]); end
t(:modified) { a = []; a << Clr.new(a) << nil; Marshal.dump(a) }
class LD; attr_reader :data; def initialize(d) = @data = d; alias marshal_dump data; alias marshal_load initialize; end
t(:ivar_copy) { s = +"payload"; s.instance_variable_set(:@t, 42); Marshal.load(Marshal.dump(LD.new(s))).instance_variable_get(:@t) }
class LDF < LD; def initialize(*) = (super; freeze); alias marshal_load initialize; end
t(:ivar_frozen) { s = +"payload"; s.instance_variable_set(:@t, 42); Marshal.load(Marshal.dump(LDF.new(s))) }
t(:sym_ivar) { Marshal.load("\x04\x08I:\x0bKernel\x06I:\x07@a\x06:\x07@be;\x00o:\x0bObject\x000") }
