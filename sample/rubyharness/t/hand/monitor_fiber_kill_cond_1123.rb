# Monitor: 持ち主は Fiber（別の Fiber の try_enter は false）・kill されたスレッドが残した数を引き継がない・
# MonitorMixin#new_cond の ConditionVariable は @monitor / @cond を持つ（test_monitor、11/23）
require "monitor"
mon = Monitor.new
mon.enter
p Fiber.new { mon.try_enter }.resume, mon.mon_owned?
mon.exit
m3 = Monitor.new
th = Thread.start { m3.enter; Thread.current.kill }
th.join
m3.enter; m3.exit
p Thread.start { m3.enter; m3.exit; :ok }.value, m3.mon_locked?
class NewCondTest
  include MonitorMixin
  attr_reader :cond
  def initialize
    @cond = new_cond
    super
  end
end
o = NewCondTest.new
p o.cond.instance_variables, o.cond.instance_variable_get(:@monitor).class
m4 = Monitor.new
m4.synchronize { m4.synchronize { p m4.mon_owned? } }
p m4.mon_locked?
