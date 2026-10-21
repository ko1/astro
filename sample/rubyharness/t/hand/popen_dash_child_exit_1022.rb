# IO.popen("-") child: the block ends in _exit(0) whatever ends it (CRuby rb_protect); at_exit does not run.
[ "exit 3", "abort 'ab'", "raise 'r'", "throw :x", "Process.kill(:TERM, $$); sleep 1", "exit! 5", "at_exit { $stdout.print 'AE' }; nil" ].each do |code|
  r = IO.popen("-") { |io| if !io then STDERR.reopen(STDOUT); eval(code) else io.read end }
  p [code, r, $?.exitstatus, $?.termsig]
end
