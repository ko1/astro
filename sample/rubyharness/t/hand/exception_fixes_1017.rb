# Exception / Warning / END handlers / break out of class-defining blocks (2026-10-17)
require "rbconfig"
def t(tag) = (r = yield; puts "#{tag}: #{r.inspect}") rescue puts("#{tag}: #{$!.class}: #{$!.message}")
t(:insp) { [Exception.new("foo\nbar").inspect, Exception.new("a\tb").inspect, Exception.new("").inspect, Exception.new("x y").inspect, RuntimeError.new("é\n").inspect] }
e = RuntimeError.new("x")
t(:sbt1) { e.set_backtrace(1) }
t(:sbt2) { e.set_backtrace([1]) }
t(:sbt3) { e.set_backtrace(caller_locations(0, 1) + ["foo"]) }
t(:sbt4) { e.set_backtrace(["foo"] + caller_locations(0, 1)) }
t(:sbt5) { e.set_backtrace("foo"); e.backtrace }
t(:sbt6) { e.set_backtrace(nil); e.backtrace }
module TT; class Ex; end; end
def x(*) = nil
t(:kw) { x(**TT::Ex.new) }
t(:blk) { x(&TT::Ex.new) }
t(:mf) { (Module.new { module_function :foo } rescue $!.message.sub(/0x\h+/, "0x")) }
t(:mf2) { (Class.new { private :foo } rescue $!.message.sub(/0x\h+/, "0x")) }
exc = Class.new(RuntimeError) { attr_reader :arg; def initialize(msg = nil) = (@arg = msg; super(msg)) }
t(:opt1) { begin; raise exc, "foo" => "bar", foo: "bar"; rescue exc => e2; e2.arg; end }
t(:opt2) { begin; raise exc, "foo" => "bar", foo: "bar", cause: RuntimeError.new("zzz"); rescue exc => e2; [e2.arg, e2.cause]; end }
t(:ww1) { Warning.warn nil }
t(:ww2) { Warning.warn 1 }
ec = Class.new(StandardError) { def backtrace = :backtrace }
t(:wbt) { begin; raise ec; rescue ec => e3; [($@ rescue $!.class), (e3.full_message rescue $!.class)]; end }
t(:dump) { Marshal.load("\x04\bo:\x11RuntimeError\b:\tmesgI\"\berr\x06:\x06ET:\abt[\x00:\ncause@\x05") }
module Warning
  def self.warn(msg, category: nil) = ($w ||= []) << [msg, category]
end
$; = "www"; $; = nil
Warning[:performance] = true
class Integer; def -(x) = super; end
class Array; def max = super; end
p $w.map { |m, c| [m.sub(/\A.*?warning: /, ""), c] }
p Module.new { break 3 }
p Class.new { break 4 }
p Struct.new(:a) { break 5 }
p(Object.new.instance_eval { break 6 })
p(Module.new.module_eval { break 7 })
p(Data.define(:x) { break 8 })
p(Thread.new { 1 }.join && 9)
puts IO.popen([RbConfig.ruby, "-"], "r+", err: [:child, :out]) { |io| io.write(%q(END{n}; END{return};)); io.close_write; io.read }; p $?.exitstatus
puts IO.popen([RbConfig.ruby, "-"], "r+", err: [:child, :out]) { |io| io.write(%q(Signal.trap(:EXIT) {raise "EXIT"};END{raise "END1"};;END{raise "END2"};;END{raise "END3"};;)); io.close_write; io.read }; p $?.exitstatus
puts IO.popen([RbConfig.ruby, "-"], "r+", err: [:child, :out]) { |io| io.write(%q(END{begin; raise "inner"; rescue; raise "outer"; end};)); io.close_write; io.read }; p $?.exitstatus
puts IO.popen([RbConfig.ruby, "-"], "r+", err: [:child, :out]) { |io| io.write(%q(END{return};)); io.close_write; io.read }; p $?.exitstatus
puts IO.popen([RbConfig.ruby, "-"], "r+", err: [:child, :out]) { |io| io.write(%q(END { begin; raise "x"; rescue => e; p e.backtrace; end; p caller(0) };)); io.close_write; io.read }; p $?.exitstatus
puts IO.popen([RbConfig.ruby, "-e", "Warning.undef_method(:warn); begin; warn %q(); rescue NoMethodError => e; p e.class, e.message; end"], &:read)
