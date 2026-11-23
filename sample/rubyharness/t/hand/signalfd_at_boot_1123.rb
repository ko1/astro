# 子プロセスを待つ・trap するときに fd が増えない（koruby は signalfd を最初の待ち / trap で開き、test/lib の fd 漏れの検査に出ていた。いまは起動時に開く）
fds = -> { Dir.children("/proc/self/fd").size }
before = fds.()
system("true")
pid = spawn("true"); Process.wait(pid)
old = trap(:USR1) { }
Process.kill(:USR1, $$); sleep 0.01
trap(:USR1, old)
p fds.() - before
