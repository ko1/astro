# make test-sd-entry: `tick` mostly runs an arm that calls nothing; its other arm ends in a C method call (profiled,
# so the SD holds the method's function).  That call must not cost the common arm its entry: see check.sh.
class Clock
  def initialize
    @x = 0
    @a = 0
    @b = 40
    @log = [7]
  end

  def tick
    @x += 3
    if @a <= @b
      @a += 1
    else
      @a = 0
      @log.fetch(0, @x)
    end
  end
  attr_reader :log
end

c = Clock.new
i = 0
while i < 2_000_000
  c.tick
  i += 1
end
p c.log.size
