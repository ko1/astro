# a child forked from an at_exit handler runs the handlers left (minitest's suite runs in at_exit and a test forks)
$parent = Process.pid
at_exit do
  at_exit { puts "inner #{Process.pid == $parent ? :parent : :child}"; $stdout.flush }
  pid = fork { }
  Process.waitpid(pid)
  puts "child status #{$?.exitstatus}"
end
