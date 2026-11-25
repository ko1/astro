# Integer#upto / downto の上限が Bignum（や 4e18 以上）のブロック無しは流し読みの Enumerator、each の戻り値は受け手（11/25、todo「to_str が nil …(2)」の隣）
def t; r = yield; p r; rescue Exception => e; p [e.class, e.message]; end
t { e = 1.upto("a"); e.class }
t { e = 1.upto("a"); e.size }
t { e = 1.upto("a"); e.to_a }
t { e = 1.upto(nil); e.class }
t { e = 1.upto(nil); e.to_a }
t { e = 3.downto(Object.new); e.class }
t { e = 3.downto(:a); e.each {} }
t { 1.upto("a") { } }
t { 1.upto(3.5).to_a }
t { 3.downto(1.5).to_a }
t { 1.upto(2**70).size }
t { 1.upto(2**70).first(2) }
t { (2**70).upto(2**70+2).to_a }
t { (2**70).upto(2**70+2).each { } }
t { (2**70).downto(2**70-2).each { } }
t { 1.upto(1.0/0).first(2) }
t { 1.upto(3).each { } }
t { (2**70).upto(2**70+2).size }
t { (2**70).upto(2**70+2).with_index.to_a }
t { (2**70).downto(2**70-2).to_a }
t { (2**70).downto(2**70-2).size }
t { 1.upto(2**70).lazy.map { |x| x * 2 }.first(2) }
t { 1.upto(2**70).each { |x| break x if x == 3 } }
t { 1.downto(-2**70).first(2) }
t { 1.upto(2.0**70).first(2) }
t { 1.upto(2.0**70).size }
t { (2**70).upto(Float::INFINITY).first(2) }
t { (2**70).upto("a") }
t { (2**70).upto("a") { } }
t { (2**70).upto(2**70+1) { |x| } }
