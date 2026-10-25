# a forked child's at_exit handler that calls exit decides the child's status (minitest allow_fork)
pid = fork { at_exit { exit 7 }; exit 42 }
Process.waitpid(pid); p $?.exitstatus
pid = fork { at_exit { exit 7 } }
Process.waitpid(pid); p $?.exitstatus
pid = fork { at_exit { exit false }; exit 42 }
Process.waitpid(pid); p $?.exitstatus
