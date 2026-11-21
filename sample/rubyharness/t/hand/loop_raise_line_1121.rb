# Thread#raise into a spinning while / until / begin..end while: the exception's position is the loop's line (was 0)
def w
  x = 0
  while true
    x += 1
  end
end
def u
  x = 0
  until false
    x += 1
  end
end
def pw
  x = 0
  begin
    x += 1
  end while true
end
%i[w u pw].each do |m|
  t = Thread.new { send(m) }
  t.report_on_exception = false
  sleep 0.05
  t.raise(RuntimeError, "stop")
  begin; t.join; rescue => e; p [m, e.backtrace_locations[0].lineno, e.backtrace_locations[0].label]; end
end
