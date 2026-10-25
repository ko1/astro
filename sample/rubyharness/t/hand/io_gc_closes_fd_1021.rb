# An IO nobody holds is closed by the GC, and running out of descriptors collects once before giving up
# (CRuby's fptr finalizer and rb_gc_for_fd; test_dir's test_glob_gc_for_fd).
n0 = Dir.children("/proc/self/fd").size
tap { tap { 50.times { File.open(IO::NULL) } } }
GC.start
p Dir.children("/proc/self/fd").size - n0 < 5
Process.setrlimit(Process::RLIMIT_NOFILE, 60)
fs = []
begin
  tap { tap { (0..100).each { fs << File.open(IO::NULL) } } }
rescue Errno::EMFILE
  p :emfile
ensure
  fs.clear
end
p Dir.glob("*").empty?, File.read(IO::NULL), Dir.entries(".").size > 2
f = File.open(IO::NULL)   # held: a File nobody holds may be collected (and closed) before for_fd, as at STRESS=3
k = IO.for_fd(f.fileno, autoclose: false)
p k.autoclose?
