# `$~` in a proc whose home method has returned (Arel's dispatch-cache default proc runs gsub): the proc's own scope,
# the caller's `$~` untouched; while the home is live, the home's (2026-10-24).
class V
  def self.cache = (@c ||= Hash.new { |h, k| h[k] = :"v_#{(k.name || "").gsub("::", "_")}" })
  def self.blk = (@b ||= proc { |s| s.gsub("a", "b") })
  def self.lam = (@l ||= ->(s) { s =~ /(z)/ })
end
def t1 = (/(a)(b)/ =~ "ab"; V.cache[String]; $2)
def t2 = (/(a)(b)/ =~ "ab"; V.blk.call("xa"); $2)
def t3 = (/(a)(b)/ =~ "ab"; V.lam.call("z"); $2)
def t4 = (/(a)(b)/ =~ "ab"; V.cache[Array]; V.cache[Hash]; $2)
def t5 = (/(a)(b)/ =~ "ab"; ["q"].map(&V.blk); $2)
p t1, t2, t3, t4, t5, V.cache.values
def live1 = (h = Hash.new { |hh, k| k =~ /(x)/ }; h["x"]; $1)
def live2 = (pr = proc { |s| s =~ /(y)/ }; pr.call("y"); $1)
def live3 = (pr = proc { |s| s =~ /(y)/ }; [1].each { pr.call("y") }; $1)
def mk = proc { |s| s =~ /(q)/; $1 }
def dead1 = (/(a)(b)/ =~ "ab"; r = mk.call("q"); [$2, r])
def rec(n) = n == 0 ? proc { |s| s =~ /(r)/ } : rec(n - 1)
def dead2 = (/(a)(b)/ =~ "ab"; rec(3).call("r"); $2)
p live1, live2, live3, dead1, dead2
pr = proc { |s| s =~ /(t)/; $1 }
p pr.call("t"), $1
"zz" =~ /(z)/
p [1].map { |x| $1 }, $1
