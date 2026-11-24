# spawn の umask: は NUM2UINT（rb_num2uint）: Float は切り捨て、NaN / Inf / 範囲外は RangeError（文面は CRuby の各形）、#to_int を聞く、nil や String は TypeError（11/24）
def t(v) = (pid = Process.spawn("true", umask: v); Process.wait(pid); :ok) rescue [$!.class, $!.message]
p t(Float::NAN), t(Float::INFINITY), t(-Float::INFINITY), t(1e30), t(2**32), t(2**63), t(2**64), t(-2**63 - 1), t(-2**31 - 1)
p t(1.9), t(0o22), t(-1), t(nil), t("1")
o = Object.new; def o.to_int = 0o22
p t(o)
r = IO.popen(["sh", "-c", "umask"], umask: 0o27, &:read); p r.strip
