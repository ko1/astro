# File predicates take an IO (fstat), File.open refuses a positional mode and mode:, truncate drops the read-ahead,
# a Method#to_proc passed to Proc#call reaches the block's &b
TMPF_a = File.join(ENV["TMPDIR"] || "/tmp", "zz1019_a_#{$$}")
TMPF_t = File.join(ENV["TMPDIR"] || "/tmp", "zz1019_t_#{$$}")
[__FILE__, "/", "/dev/null"].each do |f|
  io = IO.for_fd(IO.sysopen(f))
  p %i[pipe? socket? blockdev? chardev? sticky? setuid? setgid? owned? grpowned? zero? empty? file? directory? exist? size? readable?].map { |m| File.__send__(m, io) rescue $!.class }
  io.close
end
r, w = IO.pipe; p File.pipe?(r), FileTest.pipe?(w); r.close; w.close
p (File.open(TMPF_a, 'w', :mode => 'rw+') rescue $!)
p (File.new(TMPF_a, 'w', mode: 'w') rescue $!)
p (File.open(TMPF_a, File::RDONLY, mode: 'r') rescue $!)
p (IO.new(1, 'w', mode: 'w') rescue $!)
File.open(TMPF_t, "w+") { |f| f.puts "abc"; f.puts "def"; f.rewind; p f.gets; f.truncate(3); p f.gets }
t = ->(&b) { b }
S = Struct.new(:a)
p t.call(&S.method(:new)).class, t.call(&S.method(:new).to_proc).class
def m1(x) = x
p t.call(&method(:m1)).class
pr = proc { |&b| b }
p pr.call(&method(:m1)).class
def mm(&b) = b
p mm(&method(:m1)).class
p t.call(&S.method(:new))&.call(9)
[TMPF_a, TMPF_t].each { |f| File.delete(f) if File.exist?(f) }
