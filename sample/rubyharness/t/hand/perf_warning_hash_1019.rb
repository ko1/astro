# The performance warning for redefining Hash#[] / Hash#key? itself: Warning[] and Warning.warn must not go through
# the Hash method that was just undefined.
Warning[:performance] = true
$stderr = $stdout
class Hash
  undef []
  def [](k) = :redefined
end
class Hash
  undef key?
  def key?(k) = :redefined
end
p Warning[:performance], Warning[:deprecated], {a: 1}[:a]
