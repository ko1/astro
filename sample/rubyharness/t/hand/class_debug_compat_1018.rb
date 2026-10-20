# Class.allocate is a TypeError (Ruby 4.1: no uninitialized classes); Class#allocate still allocates others.
# A constant name with a NUL keeps it in the NameError message.  $DEBUG reports every raise on $stderr.
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message.inspect}"; end
t(:alloc_class) { Class.allocate }
t(:alloc_bind) { Class.instance_method(:allocate).bind_call(Class) }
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
