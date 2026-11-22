# attr_* in a class body that runs Ruby (a user method_added, a redefinition warning) shows Module#attr_* in caller (CRuby)
$VERBOSE = true
def Warning.warn(m, **) = (puts "#{m.strip[-25..]} | #{caller(1, 3).map { _1.sub(/\A.*\//, "") }.inspect}")
class KzW2; attr_accessor :a; attr_accessor :a; end
class KzW3; def b = 1; attr_reader :b; end
class KzW4
  def self.method_added(m) = (puts "added #{m} #{caller(1, 2).map { _1.sub(/\A.*\//, "") }.inspect}")
  attr_accessor :c
end
