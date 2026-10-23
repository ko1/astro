# `rescue *list` matches each element with #=== like a plain `rescue C` (a module with its own ===),
# and fires the :rescue TracePoint event
module Matcher
  def self.===(e) = e.message == "hit"
end
list = [ArgumentError, Matcher]
r = begin
  raise "hit"
rescue *list => e
  [:caught, e.message]
end
p r
r = begin
  begin
    raise "miss"
  rescue *list
    :wrong
  end
rescue => e
  [:outer, e.message]
end
p r
ev = []
tp = TracePoint.new(:rescue) { |t| ev << [t.event, t.raised_exception.message] }
tp.enable do
  begin; raise "a"; rescue *[RuntimeError]; end
  begin; raise "b"; rescue RuntimeError; end
end
p ev
