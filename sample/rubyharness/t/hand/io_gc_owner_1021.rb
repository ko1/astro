# A dropped IO on fd 0-2 never closes the descriptor when collected (CRuby's finalizer), and an IO subclass
# built through its own #initialize owns its descriptor (not the temporary the C side made).
io = IO.open(1); io.puts "via fd 1"; io.flush; io = nil
GC.start
$stdout.puts "stdout still open"; $stdout.flush
$calls = []
class SubPipeIO < IO
  def initialize(...) = ($calls << :init; super)
end
r, w = SubPipeIO.pipe
GC.start
w.write "hi"; w.close
p r.read, $calls, r.class
class SubFile < File
  def initialize(*a) = super
end
f = SubFile.new(__FILE__); GC.start; p f.gets.start_with?("#"); f.close
