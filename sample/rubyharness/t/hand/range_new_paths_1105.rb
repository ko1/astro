# Range.new's paths after it moved into the .new cascade (2026-11-05): Range itself (frozen), a subclass without its own
# #initialize (not frozen, keeps its class), one with it, a `def self.new` that calls super, and the raises with their frames.
r = Range.new(1, 3)
p r, r.frozen?, Range.new(1, 3, true)
class R1 < Range; end
r1 = R1.new(1, 5)
p r1, r1.class, r1.frozen?, r1.to_a
class R2 < Range
  def initialize(a, b) = super(a, b, true)
end
p R2.new(1, 4).to_a, R2.new(1, 4).class
class R3 < Range
  def self.new(a, b) = [:own, super(a, b, false)]
end
p R3.new(2, 3)
p begin; Range.new(1); rescue ArgumentError => e; e.message; end
p begin; Range.new(1, "a"); rescue ArgumentError => e; [e.message, e.backtrace_locations.first.label]; end
p begin; R1.new(Object.new, 1); rescue ArgumentError => e; e.message; end
p Range.method(:new).owner
