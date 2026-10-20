# #inspect / #to_s of core objects as CRuby prints them (koruby's own @__x state stays hidden, File::Stat's mode is
# "0%o", Kernel#to_s of an ArithmeticSequence / Chain / Product is the default form); a Ractor message keeps
# shareable values as they are and frozen copies frozen; Enumerator::Chain#each hands the block over as it is
require "set"; require "stringio"; require "monitor"
objs = {q: Thread::Queue.new, sq: Thread::SizedQueue.new(1), mon: Monitor.new, rnd: Random.new(1), tg: ThreadGroup.new,
        aseq: 1.step(3), chain: [1].each + [2], prod: Enumerator.product([1]), mtx: Thread::Mutex.new,
        cv: Thread::ConditionVariable.new, set: Set[1], sio: StringIO.new, lazy: [1].lazy, gen: Enumerator.new {},
        md: "a".match(/a/), wm: ObjectSpace::WeakMap.new, st: Struct.new(:x).new(1)}
objs.each do |k, o|
  puts "#{k} #{o.to_s.gsub(/0x\h+/, "X")} | #{o.inspect.gsub(/0x\h+/, "X")}"
end
puts File.stat("/").inspect[/mode=\d+/]

port = Ractor::Port.new
Ractor.new(port) do |pt|
  s = "x".freeze
  pt.send [s]
  pt.send s
  pt.send [+"y"]
  pt.send [1, [2, "z".freeze].freeze].freeze
  pt.send({"k" => [1]})
end
a, b, c, d, h = Array.new(5) { port.receive }
p a[0].frozen?, b.frozen?, c[0].frozen?, a.frozen?, d.frozen?, d[1].frozen?, d[1][1].frozen?, h, h.frozen?

k = Class.new do
  include Enumerable
  attr_reader :is_lambda
  def each(&block) = (return to_enum unless block; @is_lambda = block.lambda?)
end
e = k.new; e.chain.each {}; p e.is_lambda; e.chain.each(&-> {}); p e.is_lambda
p [1].chain([2]).to_a, ([1].each + [2]).map { _1 * 2 }
