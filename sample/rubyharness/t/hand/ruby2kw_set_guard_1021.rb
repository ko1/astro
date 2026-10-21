# Module#ruby2_keywords: a C method warns "not defined in Ruby", a UTF-16 name reads in the message, a module
# finds Kernel's via Object (another module's), a frozen module is a FrozenError.  Set's iteration guards.
$stderr = $stdout
$VERBOSE = true
c = Class.new
s = "abcdef".encode("UTF-16LE").to_sym
c.send(:define_method, s, c.instance_method(:itself))
p c.send(:ruby2_keywords, s)
Module.new.send(:ruby2_keywords, :system)
p((Class.new { def baz(*a) = a }.freeze.send(:ruby2_keywords, :baz) rescue $!.class))
$VERBOSE = false
set = Set[1, 2]
[-> { set.each { set.compare_by_identity } }, -> { set.each { set.reset } }, -> { set.each { set.add(3) } }].each { |f| p((f.call rescue $!)) }
