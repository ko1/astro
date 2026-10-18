# Command line as CRuby (2): --backtrace-limit / --encoding / --dump / --*-encoding with no value, the limit's range,
# RUBYOPT under the cli, an unknown -E name, -C with no directory, a directory as the script, $-W (and -We / -Wx),
# the #!ruby line's own switches (-s, -p) and a shebang that is not ruby (line numbers kept, or no script).
require 'tmpdir'
K = RbConfig.ruby
def run(args, input = "", env = {}) = IO.popen([env, K, *args, err: [:child, :out]], "r+") { |io| io.write(input); io.close_write; io.read }.then { [_1.gsub(K, "PROG"), $?.exitstatus] }
p run(%w(--backtrace-limit)), run(%w(--backtrace-limit= 1)), run(%w(--backtrace-limit=-2)), run(%w(--backtrace-limit=x))
p run(%w(--backtrace-limit 2), "p Thread::Backtrace.limit"), run(%w(--backtrace-limit=1), "p Thread::Backtrace.limit", {"RUBYOPT" => "--backtrace-limit=5"})
p run(%w(--backtrace-limit=9223372036854775807), "p Thread::Backtrace.limit")
p run(%w(--encoding)), run(%w(--dump)), run(%w(--external-encoding)), run(%w(--internal-encoding)), run(%w(-E))
p run(%w(--encoding zzzq_no_such -e 1))
p run(%w(-C)), run(%w(.))
p run(%w(--dump=syntax -e) + ["p 1"]), run(%w(--dump=insns -e) + ["p 1"]).then { [_2] }, run(%w(-y -e) + ["p 1"]).then { [_2] }
p [run(%w(-W0 -e) + ["p $-W"]), run(%w(-W1 -e) + ["p $-W"]), run(%w(-W -e) + ["p $-W"]), run(%w(-Wx -e) + ["p $-W"]),
   run(%w(-We) + ["p $-W"]), run(%w(-w -W0 -e) + ["p $-W"]), run(%w(-e) + ["$VERBOSE = true; p $-W; $VERBOSE = nil; p $-W"])]
p run(%w(- -abc -def=foo -ghi-jkl -- -xyz), "#!ruby -s\np [$abc, $def, $ghi_jkl, defined?($xyz)]\n")
p run([], "#!/bin/sh\n#!shebang\n#!ruby\nputs __LINE__\n"), run([], "#! /no_such_ruby_here\np 1\n")
Dir.mktmpdir do |d|
  File.write("#{d}/pflag.rb", "#!ruby -p\n")
  p run(["#{d}/pflag.rb", "#{d}/pflag.rb"]).then { [_1.gsub(d, "D"), _2] }
end
