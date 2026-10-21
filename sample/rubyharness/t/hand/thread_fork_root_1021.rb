# A fork in a non-main thread makes that thread the child's main (rb_thread_atfork): its end ends the child,
# with at_exit, exit's status, and an escaped exception reported (status 1).
$stderr = $stdout
f = nil
th = Thread.start do
  unless f = IO.popen("-")
    STDERR.reopen(STDOUT)
    exit
  end
  Process.wait2(f.pid)
end
puts(th.join(10) ? "joined" : "timeout")
_, status = th.value
p status.success?, f.read
r, w = IO.pipe
t = Thread.new { pid = fork; if pid.nil? then at_exit { w.puts "child at_exit" }; w.puts "child #{Thread.current == Thread.main}"; exit 4; end; Process.wait2(pid) }
_, st = t.value; w.close; puts r.read; p st.exitstatus
t = Thread.new { Thread.current.report_on_exception = false; pid = fork; raise "boom" unless pid; Process.wait2(pid) }
_, st = t.value; p st.exitstatus
# a fork child's escaped exception: at_exit first, then the report on $stderr (here $stdout)
fork { at_exit { puts "child at_exit 2" }; raise "c" }
Process.wait
p $?.exitstatus
