# sprintf の幅が int を超えると ArgumentError「width too big」（以前は黙って空の文字列を返した。11/25）
def t(l) = (begin; r = yield; p [l, r.respond_to?(:size) && !r.is_a?(Integer) ? r.size : r]; rescue Exception => e; p [l, e.class, e.message[0, 80]]; end)
mx = 2**63 - 1
h = 2**62
t(:fmt1) { "%2147483648d" % 1 }
t(:fmt2) { "%.2147483648d" % 1 }
t(:fmt3) { "%99999999999999999999d" % 1 }
t(:fmt4) { "%-2147483648s" % "a" }
t(:fmt5) { "%9223372036854775807d" % 1 }
t(:fmt6) { "%-4611686018427387904s" % "a" }
t(:fmt7) { "%10d" % 1 }
t(:fmt8) { "%-10s|" % "a" }
t(:fmt9) { "%010.3f" % 3.14159 }
t(:fmt11) { "%*d" % [2**31, 1] }
t(:fmt12) { "%1$*2$d" % [1, 2**31] }
t(:fmt13) { "%c" % 10 }
