# the each block Enumerable#first handed out, called after first returned: its break has no target, a LocalJumpError
# ("unexpected break") that rescue catches, not a break that reaches the top level (CRuby test_enum test_first)
def m(&b) = b
pr = m { break 1 }
begin
  pr.call
rescue LocalJumpError => e
  p [:rescued, e.message, e.reason, e.exit_value]
end
p :after
empty = Object.new
class << empty
  attr_reader :block
  include Enumerable
  def each(&block) = (@block = block; self)
end
empty.first
begin
  empty.block.call
rescue => e
  p [:rescued2, e.class]
end
begin
  empty.block.call(5)
rescue LocalJumpError
  p :r3
end
p :end
