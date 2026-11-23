# Date / DateTime: 数でない引数は TypeError（valid_*? は false）・DateTime の端数は最後に渡した欄だけ（前の欄は invalid fraction）・offset の範囲（±1 日を含む）と警告・DateTime.today は無い・initialize_copy・1.4〜1.8 の Marshal（Date._load）（test_date_new / test_switch_hitter / test_date_marshal、11/23）
require "date"
o = Object.new
r = []
[->{Date.julian_leap?(o)}, ->{Date.gregorian_leap?(o)}, ->{Date.jd(o)}, ->{Date.new(o)}, ->{Date.new(1,o)}, ->{Date.new(1,1,o)},
 ->{Date.ordinal(o)}, ->{Date.ordinal(1,o)}, ->{Date.commercial(o)}, ->{Date.commercial(1,o)}, ->{Date.commercial(1,1,o)},
 ->{DateTime.jd(o)}, ->{DateTime.jd(1,o)}, ->{DateTime.jd(1,1,o)}, ->{DateTime.jd(1,1,1,o)},
 ->{DateTime.new(o)}, ->{DateTime.new(1,o)}, ->{DateTime.new(1,1,o)}, ->{DateTime.new(1,1,1,o)}, ->{DateTime.new(1,1,1,1,o)}, ->{DateTime.new(1,1,1,1,1,o)},
 ->{DateTime.ordinal(1,1,o)}, ->{DateTime.ordinal(1,1,1,1,o)}, ->{DateTime.commercial(1,o)}, ->{DateTime.commercial(1,1,1,1,1,o)},
 ->{DateTime.jd(1,nil)}, ->{DateTime.civil(2001,2,3,nil)}, ->{DateTime.civil(2001,2,3,1,nil)}, ->{Date.new("2001")},
 ->{Date.gregorian_leap?(2000.5)}, ->{Date.julian_leap?(Rational(9,2))}].each_with_index { |f, i|
  begin; x = f.(); r << [i, :ok, x.to_s]; rescue => e; r << [i, e.class, e.message]; end }
r.each { p _1 }
p DateTime.respond_to?(:today), Date.respond_to?(:today), Date.respond_to?(:now)
$VERBOSE = true
d = DateTime.now
[2, Rational(2,1), 1.5, Rational(-2,1), "zzz", "+25:00", Rational(1,2), "+23:59"].each { |of| x = DateTime.civil(2001,2,3,0,0,0,of); p [of, x.offset] }
d.new_offset(2); DateTime.jd(1,0,0,0,2); DateTime.ordinal(2001,1,0,0,0,Rational(3,2))
p Date.civil(2001,2,3.5), DateTime.civil(2001,2,3.5)
["DateTime.civil(2001,2,3,4.5,5)", "DateTime.civil(2001,2,3,4,5.5,6)", "DateTime.civil(2001,2,3,4,5,6.5)", "DateTime.civil(2001,2,3,4,5.5)",
 "DateTime.jd(1,4,5.25)", "DateTime.jd(1.5,4)", "DateTime.jd(1,4.5)", "DateTime.jd(2451944.5)", "DateTime.jd(Rational(4903889,2), 0, 0, 0, Rational(1,3))",
 "DateTime.ordinal(2001,34,4,5.5)", "DateTime.ordinal(2001,34.5,4)", "DateTime.ordinal(2001,34.25)",
 "DateTime.commercial(2001,5,6.5)", "DateTime.commercial(2001,5,6,7.5)", "DateTime.civil(2001,2,3.5,4)", "DateTime.civil(2001,2.5,3)",
 "DateTime.civil(2001,2,3,4,5,6.5,0)", "DateTime.civil(2001,2,3,4,5.5,6,0)", "DateTime.civil(2001,2,3,4.5,0,0,'+09:00')",
 "DateTime.civil(2001,2,3,-1.5)", "DateTime.civil(2001,2,3 + 1.to_r/2)", "DateTime.civil(2001,2,3,4 + 1.to_r/2)", "DateTime.civil(2001,2,3,4,5,6+1.to_r/2).sec_fraction",
 "DateTime.civil(2001, 2)", "DateTime.civil", "DateTime.civil(2001,2,3,24)", "DateTime.civil(2001,2,3,23.5)", "DateTime.civil(2001,2,3,-1,-1,-1.5)", "DateTime.civil(2001,2,3,23,59,59.999)",
 "DateTime.civil(2001,2,3,0,0,0,1).offset", "DateTime.civil(2001,2,3,0,0,0,-1).offset", "DateTime.civil(2001,2,3,0,0,0,Rational(1,1)).offset",
 "DateTime.civil(2001,2,3,0,0,0,'+24:00').offset", "DateTime.civil(2001,2,3,0,0,0,'+23:59:59').offset", "DateTime.civil(2001,2,3,0,0,0,Rational(49710,1)).offset",
 "DateTime.civil(2001,2,3,12,0,0,'+09:00', Date::ENGLAND)", "DateTime.new(2001,2,3,4,5,6,'+7').to_s", "DateTime.civil(-4712,1,1,0,0,0,'+0900')",
].each { |e| print e, " => "; p((eval(e) rescue $!)) }
o=Object.new; p Date.valid_jd?(o), Date.valid_jd?(nil), Date.valid_civil?(o,1,1), Date.valid_civil?(2001,2,3.5), Date.valid_civil?(2001.5,2,3), Date.valid_ordinal?(1,o), Date.valid_commercial?(1,1,o), Date.valid_ordinal?(2001,34.5), Date.valid_commercial?(2001,5.5,6), Date.valid_date?(2001,2,29)
t=DateTime.now; t.__send__(:initialize_copy, Date.new(2001,2,3)); p t, t.class
t=DateTime.now; t.__send__(:initialize_copy, DateTime.new(2001,2,3,4,5,6.5,"+9")); p t
d=Date.today; p((d.__send__(:initialize_copy, DateTime.new(2001,2,3,4,5,6,"+9")) rescue $!)); p((d.__send__(:initialize_copy, Object.new) rescue $!))
d2 = Date.new(2001,2,3).dup; p d2, Date.new(2001,2,3).clone.frozen?, DateTime.new(2001,2,3,4,5,6,"+9").dup
["\x04\x03u:\x01\x04Date\x01\v\x04\x03[\x01\x02i\x03\xE8i%T", "\x04\x06u:\tDate\x0F\x04\x06[\ai\x03\xE8i%T",
 "\x04\bu:\tDateP\x04\b[\bo:\rRational\a:\x0F@numeratori\x03\xCF\xD3J:\x11@denominatori\ai\x00o:\x13Date::Infinity\x06:\a@di\xFA",
 "\x04\bu:\rDateTime`\x04\b[\bo:\rRational\a:\x0F@numeratorl+\b\xC9\xB0\x81\xBD\x02\x00:\x11@denominatori\x02\xC0\x12o;\x00\a;\x06i\b;\ai\ro:\x13Date::Infinity\x06:\a@di\xFA",
 "\x04\bU:\tDate[\bU:\rRational[\ai\x03\xCF\xD3Ji\ai\x00o:\x13Date::Infinity\x06:\a@di\xFA"].each { |s|
  s = s.b
  d = (Marshal.load(s) rescue $!); p d; p [d.ajd, (d.offset if d.is_a?(DateTime)), d.start] if d.is_a?(Date) }
p Date._load(Marshal.dump([2451944*2-1].then { [Rational(4903887,2), 0, Date::GREGORIAN] })) rescue p $!
