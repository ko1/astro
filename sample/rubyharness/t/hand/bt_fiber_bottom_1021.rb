# A frame with no line of its own at the bottom of a fiber prints "file:in 'label'" (CRuby's location_format for
# lineno 0); Enumerator#next over its C helper is one frame; a line-0 eval position has no ":0".
def foo
  return to_enum(__method__) unless block_given?
  raise "x"
  yield 1
end
enum = foo
begin; enum.next; rescue => e; p e.backtrace.map { _1.sub(/\A.*\//, "") }; end
e = [1].each; e.next
begin; e.next; rescue StopIteration => x; p x.backtrace.map { _1.sub(/\A.*\//, "") }; end
begin; eval("raise 'y'", nil, "f", 0); rescue => z; p z.backtrace[0]; end
p Fiber.new { caller_locations(0).map(&:to_s).map { _1.sub(/\A.*\//, "") } }.resume
