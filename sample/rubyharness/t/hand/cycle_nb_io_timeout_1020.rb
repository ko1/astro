# A blockless Array#cycle(n) cycles when run (a count past a Fixnum used to hang building n copies);
# IO#timeout bounds a blocking read and what was read before the limit stays in the stream
require "socket"

n = 2**62
p [:foo, :bar].cycle(n).size, {foo: 1, bar: 2}.cycle(n).size, [:foo].cycle(n).first(3)
e = [1, 2].cycle(3)
p e.size, e.to_a, e.first(4), e.inspect, [1, 2].cycle(0).to_a, [].cycle(5).size, [1, 2].cycle(-1).size

i, o = UNIXSocket.pair
i.timeout = 0.01
p((i.read rescue $!.class), (i.gets rescue $!.class), i.timeout)
o.write("Hello")
p((i.read(10) rescue $!.class), i.read_nonblock(5))
o.write("header\n" + "x" * 100)
p i.gets
p((i.read(200) rescue $!.class), i.read(100).size)
i.timeout = nil
o.close
p i.read
p(begin; i.timeout = -1; rescue => x; x.class; end, begin; i.timeout = "x"; rescue => x; x.class; end)
