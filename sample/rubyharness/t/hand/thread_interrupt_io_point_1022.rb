# An :on_blocking Thread#raise is delivered at puts / print / IO#write (before the text is written), but not at p.
def run(&body)
  waiting = true
  ready = Thread::Queue.new
  t = Thread.new {
    Thread.current.report_on_exception = false
    Thread.handle_interrupt(RuntimeError => :on_blocking) {
      ready << true
      nil while waiting
      body.call
    }
    :finished
  }
  ready.pop
  t.raise RuntimeError, "async"
  waiting = false
  begin
    t.value
  rescue RuntimeError => e
    e.message
  end
end
p run { puts "ng-puts" }
p run { print "ng-print\n" }
p run { $stdout.write("ng-write\n") }
p run { p :p_is_not_a_point; :x }
