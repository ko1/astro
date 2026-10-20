# at exit the killed threads see the main thread dead; -d makes a thread's exception abort the main thread
require "rbconfig"
run = ->(*args, code) { IO.popen([RbConfig.ruby, *args, "-e", code], err: File::NULL, &:read) }
puts run.(<<~'RUBY')
  q = Thread::Queue.new
  Thread.new(Thread.current) {|mth|
    begin
      q.push nil
      mth.run
      Thread.pass until mth.stop?
      p :mth_stopped
    ensure
      puts "#{mth.alive?} #{mth.status} #{Thread.current.status}"
    end
  }
  q.pop
RUBY
code = "p Thread.abort_on_exception; begin; t = Thread.new { raise }; Thread.pass until t.stop?; sleep 0.2; p 1; rescue; p 2; end"   # the abort reaches main asynchronously (CRuby 4.1)
puts run.("-d", code)
puts run.(code)
