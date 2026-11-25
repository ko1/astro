# NaN を端に持つ範囲は作れない: ArgumentError「bad value for range」（Float::NAN..1・1..Float::NAN・Range.new。11/25）
def t(l) = (begin; r = yield; p [l, r]; rescue Exception => e; p [l, e.class, e.message[0, 80]]; end)
t(1) { Float::NAN..1 }
t(2) { 1..Float::NAN }
t(3) { Range.new(Float::NAN, 1) }
t(4) { Range.new(1, "a") }
t(5) { (1.."a") }
t(6) { ("a"..1) }
t(7) { Range.new(1, nil) }
t(8) { Range.new(nil, nil) }
t(9) { Range.new(Object.new, Object.new) }
t(10) { Range.new(1, 2, true) }
t(11) { Range.new(1.5, Float::INFINITY) }
t(12) { (Float::NAN..Float::NAN) }
t(13) { (0.0/0.0)..(0.0/0.0) }
t(14) { (1..2.5) }
t(15) { (1r..2) }
t(16) { (:a..:b) }
t(17) { (:a..1) }
t(18) { ([1]..[2]) }
t(19) { ([1]..2) }
t(20) { (nil..Float::NAN) }
t(21) { eval("Float::NAN..1") }
t(22) { x = Float::NAN; (x..x+1) }
