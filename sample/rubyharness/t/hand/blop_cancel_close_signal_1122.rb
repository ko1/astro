# blop の待ちが別の理由で終わる: IO#timeout・close・Thread#kill / #raise・trap・fork の子（取り消した読み出しのデータを捨てない）
def t(tag) = (puts "#{tag}: #{(yield).inspect}" rescue puts("#{tag}: #{$!.class}: #{$!.message[0, 60]}"))
t(:io_timeout) do
  a, _b = IO.pipe
  a.timeout = 0.02
  begin; a.read(1); rescue IO::TimeoutError => e; e.class; end
end
t(:timeout_then_data) do
  a, b = IO.pipe
  a.timeout = 0.02
  r1 = (a.read(2) rescue $!.class)
  b.write("zz")
  a.timeout = nil
  [r1, a.read(2)]
end
t(:close_while_waiting) do
  a, _b = IO.pipe
  q = Queue.new
  th = Thread.new { begin; q << 1; a.read(1); rescue IOError => e; e.class; end }
  q.pop; Thread.pass
  a.close
  th.value
end
t(:kill_reader) do
  a, b = IO.pipe
  th = Thread.new { a.read(1) }
  Thread.pass
  th.kill; th.join
  b.write("k")
  [th.status, a.read(1)]
end
t(:raise_reader) do
  a, _b = IO.pipe
  q = Queue.new
  th = Thread.new { begin; q << 1; a.read(1); rescue => e; e.message; end }
  q.pop
  th.raise("stop")
  th.value
end
t(:trap_during_wait) do
  got = []
  old = trap(:USR1) { got << :usr1 }
  a, b = IO.pipe
  Thread.new { sleep 0.02; Process.kill(:USR1, $$); sleep 0.02; b.write("k") }
  v = a.read(1)
  trap(:USR1, old)
  [v, got]
end
t(:fork_child_threads) do
  pr, pw = IO.pipe
  pid = fork do
    pr.close
    x, y = IO.pipe
    th = Thread.new { x.read(2) }
    y.write("ok")
    pw.write(th.value); pw.close
    exit!(0)
  end
  pw.close
  r = pr.read
  Process.wait(pid)
  [r, $?.exitstatus]
end
t(:parent_waiter_survives_fork) do      # 親で待っているスレッドは fork の後も起きる（子が epoll の集合 / ring を作り直す）
  a, b = IO.pipe
  th = Thread.new { a.read(2) }
  Thread.pass
  pid = fork { exit!(0) }
  Process.wait(pid)
  b.write("pp")
  th.value
end
