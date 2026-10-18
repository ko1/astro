# Lazy: take(n) does not run the earlier ops on an n+1-th value, take before / after flat_map, flat_map through
# #to_ary, take(0) never runs the source (zip too), cycle's size.  IO#each(sep) without a block counts lines.
# Object: an object's singleton class lists its class's singleton methods, an undef'd #method_missing called bare,
# `private` with no arguments inside a method warns.
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message.gsub(/0x\h+/, 'XX')}"; end
def Warning.warn(msg, **) = puts("warn: #{msg.sub(/\A.*?warning: /, '')}")
seen = []
t(:map_take) { [(0..Float::INFINITY).lazy.map { |i| seen << i; i }.take(3).to_a, seen] }
seen2 = []
t(:wi_take) { [(0..Float::INFINITY).lazy.with_index.map { |i, j| seen2 << j; i }.take(3).to_a, seen2] }
t(:take_fm) { [[1, 2].lazy.take(1).flat_map { [_1, _1] }.to_a, [1, 2, 3].lazy.flat_map { [_1, _1] }.take(3).to_a] }
ta = Struct.new(:value) { def to_ary = [:to_ary, value] }
t(:fm_to_ary) { [[1, 2].lazy.flat_map { ta.new(_1) }.force, (1..2).lazy.flat_map { ta.new(_1) }.to_a] }
bomb = Object.new.extend(Enumerable); def bomb.each = raise("boom")
t(:take0) { [bomb.lazy.take(0).map(&:itself).to_a, bomb.lazy.take(0).zip(1..3).to_a, bomb.lazy.take(0).sort, (bomb.lazy.take(0).each { } ; :ok)] }
t(:cycle_size) { l = [1, 2, 3].lazy; [l.cycle(0).size, l.cycle(2).size, l.cycle.size, [].lazy.cycle.size, 4.times.inject(l) { |e| e.cycle(1 << 20) }.size] }
require 'tmpdir'
t(:each_lineno) do
  Dir.mktmpdir do |d|
    File.write("#{d}/p", "a\nb\n\nc\n\nd\n")
    File.open("#{d}/p") { |f| e = f.each(""); [f.lineno, e.to_a, (f.rewind; f.each_line.map(&:chomp)), f.lineno] }
  end
end
c = Class.new { def self.foo; end }
t(:sing_methods) { o = c.new.singleton_class; [o.singleton_methods, o.singleton_methods(false), c.singleton_class.singleton_methods(false)] }
t(:mm_undef) { Class.new { undef_method :method_missing }.new.method_missing }
t(:mm_undef_arg) { Class.new { undef_method :method_missing }.new.method_missing(:zz) }
t(:private_in_method) { Class.new { def self.f = private; f }; :done }
t(:private_in_body) { Class.new { private }; :done }
