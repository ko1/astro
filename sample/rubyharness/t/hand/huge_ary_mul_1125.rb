# Array#* の count が long に収まる Bignum（2**62 以上）: 空なら []、それ以外は ArgumentError「argument too big」、負は negative argument（String#* と同じ扱い。11/25）
def t(l) = (begin; r = yield; p [l, r.respond_to?(:size) && !r.is_a?(Integer) ? r.size : r]; rescue Exception => e; p [l, e.class, e.message[0, 80]]; end)
mx = 2**63 - 1
h = 2**62
t(:mul9) { [1] * mx }
t(:mul10) { [1] * h }
t(:mul27) { Array.new(2) * h }
t(:mul32) { [].product([1] * h) }
