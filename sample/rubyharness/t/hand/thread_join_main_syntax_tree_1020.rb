# Thread#join of the main thread from another thread; a new thread inherits handle_interrupt masks;
# #syntax_tree is nil where CRuby keeps no source (eval, a changed file) and ignores the __END__ data
require "tmpdir"

p Thread.new(Thread.current) { |t| begin; t.join; rescue ThreadError => e; e.message; end }.value
p((Thread.current.join rescue $!.message))

q = Thread::Queue.new
Thread.handle_interrupt(RuntimeError => :never) do
  done = false
  th = Thread.new do
    q.push :started
    r = []
    begin
      Thread.pass until done
      r << :deferred
      Thread.handle_interrupt(Object => :immediate) {} if Thread.pending_interrupt?
    rescue RuntimeError
      r << :raised
    end
    r
  end
  q.pop
  th.raise
  done = true
  p th.value
end

p eval("proc { :ok }").syntax_tree, eval("def stx_eval_1020 = 1; method(:stx_eval_1020)").syntax_tree
Dir.mktmpdir do |dir|
  path = File.join(dir, "t.rb")
  File.write(path, "def stx_a_1020 = :ok\n__END__\noriginal\n")
  load path
  File.write(path, "def stx_a_1020 = :ok\n__END__\nchanged\n")
  p method(:stx_a_1020).syntax_tree.class
  File.write(path, "def stx_a_1020 = :changed\n")
  p method(:stx_a_1020).syntax_tree
end
