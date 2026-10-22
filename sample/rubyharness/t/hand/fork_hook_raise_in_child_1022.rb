# A Process._fork hook that raises in the child ends the child there (CRuby's rb_call_proc__fork: ruby_stop when
# getpid() changed): the exception must not unwind into the copy of the parent's code (a `rescue` around the fork
# ran in the child too, and the child went on running the rest of the program).
module BadForkTracker
  def _fork
    pid = super
    raise "exception during fork in child" if pid == 0
    pid
  end
end
Process.singleton_class.prepend(BadForkTracker)
$stderr.reopen(File::NULL)
r, w = IO.pipe
main = Process.pid
begin
  fork { w.puts "block ran in #{Process.pid == main ? 'parent' : 'child'}" }
rescue StandardError
  w.puts "rescued in #{Process.pid == main ? 'parent' : 'child'}"
end
exit!(0) unless Process.pid == main      # a child that came back here must not go on (it would wait on the pipe)
pid = fork
w.puts "after fork in #{Process.pid == main ? 'parent' : 'child'} (#{pid.class})"
Process.waitall
w.close
p r.read.lines.sort
p $?.exitstatus
