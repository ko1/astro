module Kernel
  alias_method :__tmp_g, :instance_variable_get
  alias_method :instance_variable_get, :instance_variable_set
  alias_method :instance_variable_set, :__tmp_g
end
class << Thread; alias_method :__c, :current; remove_method :current; end
p :swapped
q = Queue.new; q << 1; p q.pop
p Fiber.scheduler
