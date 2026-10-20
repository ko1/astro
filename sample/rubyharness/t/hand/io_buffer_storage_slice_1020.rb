# IO::Buffer 4.1: Buffer.new makes a Storage, slices are IO::Buffer::Slice views relative to their parent
# (valid again once the parent grows back), #source / #advance, a frozen parent makes its views read-only,
# a mask overlapping the destination is refused, and the experimental warning comes once
def t(tag)
  r = yield
  puts "#{tag}: #{r.inspect.gsub(/0x\h{16}/, "ADDR")}"
rescue Exception => e
  puts "#{tag}: #{e.class}: #{e.message.gsub(/0x\h{16}/, "ADDR")}"
end
b0 = IO::Buffer.new(2)
IO::Buffer.new(2)
t(:classes) { b = IO::Buffer.new(8); [b.class, b.slice(1, 2).class, b.slice.slice.class, b.dup.class, b.slice.dup.class, IO::Buffer.for("x").class] }
t(:allocate) { IO::Buffer.allocate }
t(:slice_new) { b = IO::Buffer.for("abcdef"); s = IO::Buffer::Slice.new(b, 2, 3); [s.get_string, s.source.equal?(b), s.respond_to?(:free), IO::Buffer::Slice.respond_to?(:for)] }
t(:source) do
  m = +"abc"; f = "xyz".freeze
  a = IO::Buffer.for(m); c = IO::Buffer.for(f)
  r = [IO::Buffer.new(4).source, a.source, a.source.frozen?, a.source.equal?(m), c.source.equal?(f)]
  IO::Buffer.for(m) { |x| r << x.source.equal?(m) }
  t2 = a.transfer
  r << a.source << t2.source
end
t(:relative) do
  b = IO::Buffer.new(8); b.set_string("abcdefgh")
  s = b.slice(2, 4); s2 = s.slice(1, 2)
  r = [s2.get_string]
  b.resize(3); r << s.valid? << s2.valid? << (s2.get_string rescue $!.class)
  b.resize(8); r << s.valid? << s2.valid? << s2.get_string.bytesize
end
t(:advance) do
  b = IO::Buffer.for("abcdef"); s = b.slice(1, 4)
  r = [s.advance(2).get_string, s.size, b.advance(1).get_string]
  r << (s.advance(5) rescue $!.message) << (s.advance(-1) rescue $!.message) << (IO::Buffer.new(4).advance(1) rescue $!.class)
end
t(:frozen_parent) do
  b = IO::Buffer.new(4); s = b.slice(0, 2); b.freeze
  [b.readonly?, s.readonly?, (s.set_value(:U8, 0, 1) rescue $!.class), (b.set_value(:U8, 0, 1) rescue $!.class)]
end
t(:frozen_self) { s = IO::Buffer.new(4).slice(0, 2).freeze; [s.readonly?, (s.clear rescue $!.class)] }
t(:mask_overlap) do
  b = IO::Buffer.new(8)
  [(b.slice(0, 4).xor!(b.slice(2, 4)) rescue $!.message), b.slice(0, 4).xor!(b.slice(4, 4)).size,
   b.slice(0, 4).and!(IO::Buffer.new(2)).size, (b.or!(IO::Buffer.new(0)) rescue $!.message)]
end
t(:to_s) { b = IO::Buffer.new(4); [b.to_s, b.slice(1, 2).to_s, IO::Buffer.for("ab").to_s] }
t(:frozen_msg) { IO::Buffer.new(1).freeze.free }
p b0.size
