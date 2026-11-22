# 所有者でない Monitor#exit / mon_exit の backtrace は 'Thread::Monitor#exit' 1 段（prelude の mon_check_owner を出さない）
m = Monitor.new
begin; m.exit; rescue ThreadError => e; p e.message, e.backtrace.map { _1.sub(/\A.*\//, "") }; end
begin; m.mon_exit; rescue ThreadError => e; p e.backtrace.first.sub(/\A.*\//, ""); end
c = m.new_cond
begin; c.signal; rescue ThreadError => e; p e.message; end
m.synchronize { c.signal; p :ok }
