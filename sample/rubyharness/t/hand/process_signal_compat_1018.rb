# waitpid(WUNTRACED) on a stopped child, a FIFO redirect with the reader in another thread, a trap raising out of
# system(:in => fifo), cyclic fd redirects, SignalException.new arity, kill with #to_str, CONT/WINCH ignored, Signal.list.
pid = fork { Process.kill(:STOP, Process.pid) }
_, st = Process.waitpid2(pid, Process::WUNTRACED)
p st.stopped?
Process.kill(:CONT, pid)
_, st = Process.waitpid2(pid)
p st.exited?, st.success?
p((SignalException.new rescue $!), (SignalException.new(-1) rescue $!), (SignalException.new("SIGINT") rescue $!))
o = Object.new; def o.to_str; "SIGUSR1"; end
trap(:USR1) { puts "usr1" }; Process.kill(o, $$); sleep 0.05
p((Process.kill(Object.new, $$) rescue $!))
p Signal.list.keys.map(&:object_id) == Signal.list.keys.map(&:object_id), Signal.list.keys.sort, Signal.signame(29)
Process.kill(:CONT, $$); Process.kill(:WINCH, $$); sleep 0.05; p :still_here
require 'tmpdir'
Dir.mktmpdir { |d| Dir.chdir(d) {
  File.mkfifo("fifo")
  t1 = Thread.new { system("echo", "output to fifo", :out => "fifo") }
  t2 = Thread.new { IO.popen(["cat", :in => "fifo"]) { |f| f.read } }
  p t1.value, t2.value
  p system("true"), system("false")
} }
def with_pipes(n) = (ps = Array.new(n) { IO.pipe }; begin; yield ps; ensure; ps.flatten.each { _1.close rescue nil }; end)
[-1, 1].each do |d|
  with_pipes(5) { |pipes|
    ios = pipes.flatten; h = {}
    ios.length.times { |i| h[ios[i]] = ios[(i + d) % ios.length] }
    h2 = h.invert
    child_wfds = pipes.map { |r, w| h2[w].fileno }
    pid = spawn(RbConfig.ruby, "-e", "[#{child_wfds.join(',')}].each {|fd| IO.new(fd, 'w').puts fd }", h)
    p pipes.map { |r, w| r.gets == "#{h2[w].fileno}\n" }
    Process.wait pid
  }
end
Dir.mktmpdir { |d| Dir.chdir(d) {
  File.mkfifo("fifo")
  out = IO.popen([RbConfig.ruby, "-e", 'trap(:USR1) { raise IOError, "trapped" }; puts "start"; STDOUT.flush; begin; system("cat", :in => "fifo"); rescue IOError => e; puts e.message; end']) { |io|
    l = io.gets; sleep 0.3; Process.kill(:USR1, io.pid); l + io.read }
  p out, $?.success?
} }
