class PA < Array; def inspect = "x"; end
class PH < Hash; def inspect = "hh"; end
class PS < String; def inspect = "ss"; end
class PP < Array; end
p PA[1], PH.new, PS.new("a"), PP[1, 2]
p [PA[1]], { PS.new("k") => PH.new }
p PA[1]
x = p(PS.new("q")); puts x.class
class PR < Range; def inspect = "rr"; end
p PR.new(1, 2)
class PE < StandardError; def inspect = "ee"; end
p PE.new("m")
class PT < Struct.new(:a); def inspect = "st"; end
p PT.new(1), Struct.new(:z).new(3)
require "set"; p Set[1, 2]
class PN < Array; def inspect = 5; end
p PN[1] rescue p $!.class
class PX < String; def inspect = raise("boom"); end
begin; p PX.new; rescue => e; puts e.message; end
o = Object.new; def o.inspect = "obj"; p o
s = "plain"; def s.inspect = "single"; p s, "other"
