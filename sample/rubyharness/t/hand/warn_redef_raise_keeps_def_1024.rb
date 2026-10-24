# The redefinition a raising Warning.warn interrupts is in place, and method_added / singleton_method_added did not run (CRuby)
module Warning; def self.warn(m, **) = raise(RuntimeError, "W"); end
$VERBOSE = true
k = Class.new do
  def self.method_added(m) = (($added ||= []) << m)
  def a = 1
  attr_reader :r
end
$added = []
(k.class_eval { def a = 2 } rescue p $!.message)
(k.send(:define_method, :a) { 3 } rescue p $!.message)
(k.class_eval { attr_reader :r } rescue p $!.message)
p $added, k.new.a
o = Object.new
def o.z = 1
(eval("def o.z = 2") rescue p $!.message)
p o.z
