# Regexp.new / Regexp.compile の 3 つ目の位置引数（符号化）は 3.3 で無くなった: ArgumentError（監査 124、11/25）
def t; r = yield; p r; rescue Exception => e; p [e.class, e.message]; end
t { Regexp.new("a", nil, "n") }
t { Regexp.new("a", "i", "n") }
t { Regexp.new("a", true, "n") }
t { Regexp.new("a", nil, nil) }
t { Regexp.new("a", nil, "n", 1) }
t { Regexp.compile("a", nil, "n") }
t { Regexp.new("a") }
t { Regexp.new("a", 1) }
t { Regexp.new("a", timeout: 1) }
t { Regexp.new("a", nil, timeout: 1) }
t { Regexp.new("a", nil, "n", timeout: 1) }
t { Regexp.allocate.send(:initialize, "a", nil, "n") }
t { Regexp.new }
t { Class.new(Regexp).new("a", nil, "n") }
