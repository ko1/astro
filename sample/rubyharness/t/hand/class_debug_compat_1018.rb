# Class.allocate is a class with nothing above it: no instances, no subclasses, no superclass (TypeError).
# A constant name with a NUL keeps it in the NameError message.  $DEBUG reports every raise on $stderr.
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message.inspect}"; end
c = Class.allocate
t(:alloc_class) { c.class }
t(:alloc_new) { c.new }
t(:alloc_new_arg) { c.new(1) }
t(:alloc_super) { c.superclass }
t(:alloc_inherit) { Class.new(c) }
t(:alloc_alloc) { c.allocate }
t(:rational_alloc) { Class.instance_method(:allocate).bind_call(Rational).class }
t(:const_nul_get) { Object.const_get("String\0") }
t(:const_nul_defined) { Object.const_defined?("String\0") }
t(:const_nul_sym) { Object.const_get(:"Str\0ing") }
$stderr = $stdout
$DEBUG = true
begin; raise "dbg1"; rescue; end
begin; raise ArgumentError; rescue; end
begin; exit 3; rescue SystemExit; end
$DEBUG = false
begin; raise "quiet"; rescue; end
$stderr = STDERR
t(:done) { :ok }
