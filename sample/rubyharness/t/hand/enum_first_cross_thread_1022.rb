# Enumerator#first / take fed from another thread: the stop is CRuby's break across threads (LocalJumpError in
# that thread, rescued there), and the value still reaches first. [Bug #18649]
@log = []
def lg(a) = @log << a
def execute(task)
  begin
    lg :before
    value = task.call
    lg :never
  rescue StandardError => ex
    lg [:rescue, ex.class]
  end
  lg :end
end
def foo
  Thread.new { execute(-> { yield 42 }) }.join
end
p to_enum(:foo).first, @log
e = Enumerator.new { |y| Thread.new { begin; y << 1; y << 2; rescue => ex; p ex.class; end }.join; y << 3 }
p e.first(2), e.take(1)
p [1, 2, 3].each_slice(2).first, (1..Float::INFINITY).lazy.map { _1 * 2 }.first(2)
