# Thread.current.raise under handle_interrupt(Object => :on_blocking) waits for the next blocking point (sleep),
# which takes it before parking; with no mask it raises at once, with :never after the block.
r = nil
q = Thread::Queue.new
e = Class.new(Exception)
th_s = Thread.current
th = Thread.start {
  begin
    Thread.handle_interrupt(Object => :on_blocking) {
      begin
        q.pop
        Thread.current.raise RuntimeError, "will raise in sleep"
        r = :ok
        sleep
      ensure
        th_s.raise e, "raise from ensure", $@
      end
    }
  rescue RuntimeError => x
    p [:inner, x.message]
  end
}
begin; q << true; th.join; rescue e => x; p [:outer, x.message]; end
p r
p((Thread.current.raise("now") rescue $!.message))
begin; Thread.handle_interrupt(RuntimeError => :never) { Thread.current.raise "later"; p :still }; rescue => x; p [:after, x.message]; end
