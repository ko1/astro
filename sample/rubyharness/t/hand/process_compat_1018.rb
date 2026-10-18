# spawn/system/popen: more than 256 arguments, fd redirects that must not clobber each other or the files opened
# for them (3..9 => files), [:child, fd] chains and their errors, an fd given twice to popen, a lone String in
# popen's Array (no shell), files opened before chdir:, the failing redirect named in ENOENT, Integer open flags,
# IO keys, rejected redirect values, EBADF, rlimit/uid/gid options.  Process: clock_gettime(:foo), Status#inspect
# for a signal, frozen Status, sleep's arity, frozen $0 after a multiple assignment.
require 'tmpdir'
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message}"; end
Dir.mktmpdir do |d|
  Dir.chdir(d) do
    t(:many) { IO.popen(["sh", "-c", 'echo $#', "sh", *Array.new(300, "x")], &:read) }
    t(:fd3) do
      opts = {}; 3.upto(9) { |fd| opts[fd] = ["out#{fd}", "w"] }
      system("sh", "-c", "for i in 3 4 5 6 7 8 9; do printf $i >&$i; done", opts)
      (3..9).map { |fd| File.read("out#{fd}") }
    end
    t(:child_chain) { system("sh", "-c", "printf e >&2; printf o", STDOUT => "oc", STDERR => [:child, 3], 3 => [:child, 4], 4 => [:child, STDOUT]); File.read("oc") }
    t(:child_self) { spawn("true", STDOUT => [:child, STDOUT]) }
    t(:child_unset) { spawn("true", STDOUT => [:child, 3]) }
    t(:popen_err_child) { IO.popen(["sh", "-c", "printf e >&2; printf o", err: [:child, :out]], &:read) }
    t(:popen_twice) { IO.popen(["echo", "x", STDOUT => "oo"]) {} }
    t(:popen_lone) { IO.popen(["echo bar"]) {} }
    t(:open_fail) { Process.wait spawn("true", in: "d/notexist") }
    t(:chdir_open) { Dir.mkdir("dd"); system("pwd", chdir: "dd", out: "pwdout"); [File.exist?("pwdout"), File.exist?("dd/pwdout")] }
    t(:append) { File.write("ap", "a\n"); system("echo", "0", STDOUT => ["ap", File::WRONLY | File::APPEND, 0644]); File.read("ap") }
    t(:ioarr) { system("echo", "b", [STDOUT, STDERR] => ["ab", File::WRONLY | File::CREAT | File::TRUNC, 0644]); File.read("ab") }
    t(:badval) { spawn("true", 1 => Process) }
    t(:badkey) { spawn("true", [Process] => 1) }
    t(:ebadf) { r, w = IO.pipe; fd = w.fileno; w.close; r.close; Process.wait spawn("true", fd => fd) }
    t(:rl) { [(system("true", rlimit_nofile: []) rescue $!.class), (system("true", "rlimit_cpu\0".to_sym => 1) rescue $!.message)] }
    t(:uid) { system("true", uid: Process.uid, gid: Process.gid) }
    t(:uidname) { system("true", uid: "nosuchuserx") }
  end
end
t(:clock) { [(Process.clock_gettime(:foo) rescue $!.message), (Process.clock_getres(:foo) rescue $!.message), Process.clock_gettime(:TIME_BASED_CLOCK_REALTIME).class] }
t(:status) { system("kill -TERM $$"); st = $?; [st.inspect.sub(/\d+/, "N"), st.frozen?, st.signaled?, st.termsig] }
t(:status_alloc) { Process::Status.allocate.inspect }
t(:sleep2) { sleep(1, 1) }
t(:argv0) { a, $0 = 1, "zz"; [a, $0, $0.frozen?, Process.argv0.frozen?] }
