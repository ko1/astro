# at_exit: exit in a handler is $! for the later ones; a signal raised in a handler ends the process by it.
cmds = ['trap(:INT, "DEFAULT"); at_exit { Process.kill(:INT, $$) }',
        'at_exit { puts "1:#{$!.inspect}" }; at_exit { puts "2:#{$!.inspect}" }; at_exit { exit 3 }',
        'at_exit { puts "h:#{$!.inspect}" }; raise "boom"']
cmds.each do |c|
  out = IO.popen([RbConfig.ruby, "-e", c, err: File::NULL], &:read)
  puts "exit=#{$?.exitstatus.inspect} sig=#{$?.termsig.inspect} out=#{out.inspect}"
end
