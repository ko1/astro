# a user Exception#set_backtrace runs on every raise with the backtrace, not only for raise E, msg, bt (minitest BetterError)
class BE < RuntimeError; def set_backtrace(bt) = (p [:sbt, bt.class, bt.first.class]; super); end
begin; raise BE, "boom"; rescue => e; p e.backtrace.size > 0; end
begin; raise BE.new("x"); rescue => e; p e.message; end
e = BE.new("y"); begin; raise e; rescue; end
begin; raise BE, "z", ["a:1"]; rescue => e; p e.backtrace; end
