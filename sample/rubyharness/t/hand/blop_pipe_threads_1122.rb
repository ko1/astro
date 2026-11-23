# blop（スレッドの fd 待ち）: pipe・IO.select・通常ファイル・タイマーとの混在。make test-blop が poll / epoll / io_uring の 3 つで流す
def t(tag) = (puts "#{tag}: #{(yield).inspect}" rescue puts("#{tag}: #{$!.class}: #{$!.message[0, 60]}"))
t(:pingpong) do
  a, b = IO.pipe; c, d = IO.pipe
  th = Thread.new { 500.times { d.write(a.read(1)) } }
  s = 0
  500.times { b.write("x"); s += c.read(1).size }
  th.join; s
end
t(:select_timeout) do
  rs = 3.times.map { IO.pipe }
  r = IO.select(rs.map(&:first), nil, nil, 0.02)
  rs[1][1].write("z")
  r2 = IO.select(rs.map(&:first), nil, nil, 5)
  [r, r2[0].map { |io| rs.index { |p| p[0] == io } }]
end
t(:select_write_and_read) do
  a, b = IO.pipe
  r = IO.select([a], [b], nil, 5)
  [r[0], r[1].size]
end
t(:wait_readable_timeout) { IO.pipe[0].wait_readable(0.02) }
t(:many_threads) do
  ps = 100.times.map { IO.pipe }
  ths = ps.map { |r, _| Thread.new { r.read(3) } }
  ps.each_with_index { |(_, w), i| w.write("%03d" % i) }
  ths.map(&:value) == 100.times.map { "%03d" % _1 }
end
t(:same_fd_two_readers) do
  a, b = IO.pipe
  ths = 2.times.map { Thread.new { a.read(1) } }
  b.write("pq")
  ths.map(&:value).sort
end
t(:same_fd_reader_and_writer) do         # 同じ fd に読む側と書く側（epoll は 1 つの登録に 2 つの関心）
  a, b = IO.pipe
  big = "y" * 200_000
  w = Thread.new { b.write(big); b.close; :w }
  r = Thread.new { a.read.size }
  [w.value, r.value]
end
t(:regular_file_select) { File.open(__FILE__) { |f| IO.select([f], nil, nil, 1)&.first&.size } }
t(:timer_and_fd) do
  a, b = IO.pipe
  ths = [Thread.new { sleep 0.02; :slept }, Thread.new { a.read(1) }]
  b.write("q")
  ths.map(&:value)
end
t(:gets_split_lines) do
  a, b = IO.pipe
  th = Thread.new { 3.times.map { a.gets } }
  b.write("one\ntw"); Thread.pass; b.write("o\nthree\n")
  th.value
end
t(:eof_while_parked) do
  a, b = IO.pipe
  th = Thread.new { a.read(3) }
  b.write("ab"); b.close
  th.value
end
t(:gc_while_parked) do
  a, b = IO.pipe
  th = Thread.new { a.read(5) }
  Thread.pass
  junk = 20000.times.map { "x" * 50 }; GC.start; junk = nil; GC.start
  b.write("hello")
  th.value
end
