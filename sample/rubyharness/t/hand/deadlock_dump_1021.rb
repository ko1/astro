# The deadlock `fatal` lists every live thread (main first) with where it waits.
def frame_for_deadlock_test_1
  yield
end
def frame_for_deadlock_test_2
  yield
end
q = Thread::Queue.new
t = Thread.new { frame_for_deadlock_test_1 { q.pop } }
begin
  frame_for_deadlock_test_2 { t.join }
rescue Exception => e
  p e.class
  puts e.message.lines.map { _1.gsub(/0x\h+/, "X").gsub(%r{/\S*/}, "") }.grep(/\* #<Thread|frame_for_deadlock|threads, /)
end
