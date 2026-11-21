p Thread.singleton_methods.grep(/\A__/)
p Thread.respond_to?(:__current), Thread.respond_to?(:current)
p Thread.methods.grep(/\A__/).sort
class << Thread; remove_method :current; end
begin; Thread.current; rescue NoMethodError => e; p e.backtrace_locations.map(&:label); end
m = Monitor.new rescue nil
q = Queue.new; q << 1; p q.pop
at_exit { p :at_exit_ran }
