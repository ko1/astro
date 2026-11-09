# ensure on every way out of a begin (normal end, return, break, next, throw, raise, retry), nested,
# its value discarded and its own return / raise winning.  The non-raise exits run the ensure body
# compiled into the begin's SD under AOT; the loops at the end make those paths hot.

def normal(x)
  r = []
  begin
    r << x
  ensure
    r << :ensure
  end
  r
end

def ret(x)
  return x * 2 if x > 1
  x
ensure
  @n += 1
end

def val_discarded
  begin
    :body
  ensure
    :ensure
  end
end

def ensure_wins_return
  begin
    return :body
  ensure
    return :ensure
  end
end

def ensure_raises
  begin
    :ok
  ensure
    raise "from ensure"
  end
rescue => e
  e.message
end

def raised(x)
  begin
    raise ArgumentError, "bad #{x}" if x.odd?
    x
  ensure
    @log << [:raised, x, $!.class]
  end
rescue ArgumentError => e
  e.message
end

def with_retry
  n = 0
  begin
    n += 1
    raise "again" if n < 3
    n
  rescue
    retry
  ensure
    @log << [:retry, n]
  end
end

def brk
  [1, 2, 3].each do |i|
    begin
      break i * 10 if i == 2
    ensure
      @log << [:brk, i]
    end
  end
end

def nxt
  [1, 2, 3].map do |i|
    begin
      next i * 100 if i == 2
      i
    ensure
      @log << [:nxt, i]
    end
  end
end

def thrown
  catch(:t) do
    begin
      throw :t, :caught
    ensure
      @log << [:thrown]
    end
  end
end

def nested(x)
  begin
    begin
      x += 1
    ensure
      x *= 2
    end
  ensure
    x -= 1
  end
  x
end

def locals_in_ensure(a)
  t = 0
  begin
    t = a
  ensure
    u = t + 1
    t = u * 2
  end
  [t, u]
end

def gvar_in_ensure
  begin
    :x
  ensure
    $ens = $!
  end
end

@n = 0
@log = []
p normal(1), ret(1), ret(5), val_discarded, ensure_wins_return, ensure_raises
p raised(2), raised(3), with_retry, brk, nxt, thrown, nested(3), locals_in_ensure(4), gvar_in_ensure, $ens
p @log, @n

s = 0
3_000.times do |i|
  s += normal(i).size + nested(i) + locals_in_ensure(i)[1] + ret(i)
end
p s, @n

a = nil
2_000.times { |i| begin; a = "s#{i}"; ensure; a = a + "!"; end }   # allocates inside the ensure body
p a
