class S; def block(*)=nil; def unblock(*)=nil; def kernel_sleep(*)=nil; def io_wait(*)=nil; def fiber_interrupt(*)=nil; def fiber(&b)=Fiber.new(blocking: false, &b).tap(&:resume); end
p Fiber.scheduler
Fiber.set_scheduler(S.new)
p Fiber.scheduler.class
Fiber.set_scheduler(nil)
p Fiber.scheduler
p Thread.current.instance_variables
