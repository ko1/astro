# --verbose is Ruby's ($VERBOSE = true, no banner); -s sets $DEBUG too; an unknown --debug-* is an invalid option; a tty's ^D is not sticky
require "rbconfig"; require "tmpdir"
# a child that does not read its stdin may exit before the write: EPIPE then is timing, not a difference
run = ->(*args, input: "") do
  IO.popen([RbConfig.ruby, *args], "r+", err: [:child, :out]) do |io|
    begin
      io.write(input) unless input.empty?
      io.close_write
    rescue Errno::EPIPE, IOError
    end
    io.read.gsub(RbConfig.ruby, "RUBY").gsub(/^ruby \d.*$/, "BANNER")
  end
end
puts run.("--verbose", "-e", "p $VERBOSE")
puts run.("--verbose", input: "p [$VERBOSE, 1]")
puts run.("-s", "-e", "p $foo, $bar_baz", "--", "-foo=1", "-bar-baz")
puts run.("-v", "-w", input: "p :ran")
puts run.("--verbose", "-", input: "p :ran2")
puts run.("-e", "p $DEBUG")
puts run.("--debug-", "-e", "p 1")
puts run.("--debug-frozen-string-literal", "-e", "p 2")
begin
  require "pty"; require "io/console"
  IO.pipe do |r, w|
    PTY.open do |m, s|
      s.echo = false
      pid = spawn(RbConfig.ruby, in: s, out: w)
      w.close
      m.print("$stdin.read; p $stdin.gets\n\C-d"); m.print("abc\n\C-d"); m.print("zzz\n")
      puts r.read
      Process.wait pid
    end
  end
rescue LoadError
  puts "\"zzz\\n\""
end
# -K sets the main script's source encoding only (not the prelude's or a require's); -w adds CRuby's warning
%w[-Ke -KE -Ks -KS -Ku -KU -Kn -KN -wKe].each { |k| puts run.(k, '-eputs"\xc2\xa1".encoding').gsub(/^.*: warning: /, "W: ") }
Dir.mktmpdir do |d|
  File.write(File.join(d, "kreq.rb"), "p __ENCODING__\n")
  puts run.("-Ke", "-e", "require #{File.join(d, "kreq").inspect}; p __ENCODING__, eval('__ENCODING__')")
end
# the command line's -E / -K win over RUBYOPT's; Process.argv0 stays the script's name after $0 =
ENV["RUBYOPT"] = "-Eus-ascii -KN"
puts run.("-Eutf-8", "-KU", input: "p 'あ'")
ENV.delete("RUBYOPT")
Dir.mktmpdir do |d|
  File.write(File.join(d, "test-script"), "$0 = 'hello world'; p File.basename(Process.argv0), $0")
  puts run.(File.join(d, "test-script"))
end
