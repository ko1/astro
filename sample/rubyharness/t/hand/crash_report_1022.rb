# A fatal signal writes CRuby's bug report: "[BUG] Segmentation fault at ...", RUBY_DESCRIPTION, the section
# headers; RUBY_CRASH_REPORT names a file (%e %f %p ...) or a `| command` that reads it; a SIGABRT sent by
# another process says so.  The process still dies of the signal.
require 'tmpdir'
require 'rbconfig'
ruby = RbConfig.ruby
Dir.mktmpdir do |dir|
  st = nil
  err = IO.popen([ruby, "-e", "Process.kill(:SEGV, $$); sleep", err: [:child, :out]], &:read)
  st = $?
  p [st.signaled?, st.termsig == Signal.list["SEGV"]]
  p err.lines.first.match?(/\A(-e:1: )?\[BUG\] Segmentation fault at 0x\h+\n\z/)
  p err.include?("#{RUBY_DESCRIPTION}\n\n"), err.include?("-- Control frame information ---")

  pid = spawn({"RUBY_CRASH_REPORT" => "%f.%p.log"}, ruby, "-e", "Process.kill(:SEGV, $$); sleep", chdir: dir, err: File::NULL)
  Process.wait(pid)
  logs = Dir.children(dir)
  p logs == ["-e.#{pid}.log"]
  p File.read(File.join(dir, logs[0])).match?(/\A(-e:1: )?\[BUG\] Segmentation fault/) if logs.size == 1

  out = IO.popen([{"RUBY_CRASH_REPORT" => "| /bin/cat"}, ruby, "-e", "Process.kill(:BUS, $$); sleep", err: File::NULL], &:read)
  p out.include?("[BUG] Bus Error at"), out.include?(RUBY_DESCRIPTION)

  begin   # a flake on the STRESS gate ended the script here with no output (11/23, 11/24): say what was raised
    got = nil
    IO.popen([{"RUBY_CRASH_REPORT" => File.join(dir, "abrt.log")}, ruby, "-e", "STDOUT.sync = true; puts; sleep", err: File.join(dir, "abrt.err")]) do |io|
      got = io.gets
      Process.kill(:ABRT, io.pid)
    end
    r = File.read(File.join(dir, "abrt.log"))
    p r.include?("[BUG] Aborted"), r.include?("(sent by pid #{Process.pid})")
    p [:abrt_log, r.bytesize, r[0, 300]] unless r.include?("[BUG] Aborted") && r.include?("(sent by pid #{Process.pid})")   # only when it fails: what the report said
  rescue => e
    ae = File.join(dir, "abrt.err")   # the report goes to stderr when the file cannot be opened: which one failed (11/24 gate102)
    p [:abrt_error, e.class, e.message, got, $?&.to_s, Dir.children(dir).sort, File.exist?(ae) ? File.read(ae)[0, 300] : nil]
  end
end
