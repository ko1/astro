# A Warning.warn that raises (the `warning` gem's `Warning.process { |w| raise w }`, dry-rb / hanami spec helpers) stops the
# redefinition with that exception, as CRuby's rb_warn does: def, def self., define_method, attr_*, alias_method
# (koruby dropped the exception, so the spec loaded and passed where CRuby errors)
module Warning; def self.warn(m, **) = raise(RuntimeError, m.lines.first.chomp.sub(/\A.*warning: /, "")); end
$VERBOSE = true
k = Class.new do
  def a = 1
  def self.s = 1
  attr_reader :r
  def al = 1
  def al2 = 2
end
tries = {
  def: -> { k.class_eval { def a = 2 } },
  sdef: -> { k.class_eval { def self.s = 2 } },
  define_method: -> { k.send(:define_method, :a) { 3 } },
  attr_reader: -> { k.class_eval { attr_reader :r } },
  alias_method: -> { k.send(:alias_method, :al, :al2) },
  toplevel: -> { eval("def tl = 1; def tl = 2") },
}
tries.each { |name, t| r = begin; t.call; :no_raise; rescue => e; [e.class, e.message]; end; p [name, r] }
p k.new.a, k.s
$VERBOSE = false
p k.class_eval { def a = 9 }, k.new.a
