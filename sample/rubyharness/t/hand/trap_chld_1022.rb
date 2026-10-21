# trap(:CHLD) runs (SIGCHLD is delivered like the other trapped signals); its DEFAULT is to ignore it, not raise.
got = []
IO.pipe do |r, w|
  Signal.trap(:CHLD) { got << true; w.write("?") }
  pid = fork { exit }
  Process.wait pid
  p r.wait_readable(3) ? :readable : :timeout
  pid2 = fork { sleep 0.1; exit }
  Process.wait pid2
  p r.wait_readable(3) ? :readable : :timeout
end
p got.uniq
trap(:CHLD, "DEFAULT"); pid = fork { exit }; Process.wait pid; sleep 0.05; p :default_ok
trap(:CHLD, "IGNORE") rescue p $!; pid = fork { exit 2 }; p((Process.wait(pid) rescue $!.class)); p :ignore_ok
trap(:CHLD) { print "h" }; 3.times { pid = fork { exit }; Process.wait pid }; sleep 0.05; puts; p :ok
