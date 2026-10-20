# Ractor.new refuses a block that reads outer variables or yields; an unshareable Proc is not copied
# into a Ractor; IO and a Method with an unshareable receiver are never made shareable; Port#receive(timeout:)
Warning[:experimental] = false
a = 1
p((Ractor.new { a } rescue $!.class))
def m1020 = (Ractor.new { yield } rescue $!.message)
p m1020 {}
p Ractor.new(3) { |x| x * 2 }.value
x = (+"").instance_exec { method(:to_s) }
def x.to_s = raise("no")
p((Ractor.make_shareable(x) rescue $!))
io = File.open(IO::NULL)
p((Ractor.make_shareable(io) rescue $!.message.sub(/#<.*>/, "IO")), Ractor.shareable?(io.freeze))
p((Ractor.new(proc {}) {}.join rescue $!))
r = Ractor.new { Ractor.receive }
p((r.send([proc {}]) rescue $!))
r.send(42)
p r.value
port = Ractor::Port.new
p port.receive(timeout: 0.05)
port << :a
p port.receive(timeout: 1), port.receive(timeout: 0)
