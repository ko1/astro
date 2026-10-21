# `class String; undef ==` while Warning[:performance]: the warning path asks Encoding#ascii_compatible?,
# which must not need String#== (an encoding nobody had asked yet raised NoMethodError, and the warning vanished).
Warning[:performance] = true
$stderr = $stdout
class String
  undef ==
end
p Encoding::EUC_JP.ascii_compatible?, Encoding::UTF_7.ascii_compatible?, Encoding::IBM037.ascii_compatible?
class Integer
  def +(o) = 42
end
p 1 + 1
