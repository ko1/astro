# 1 引数の respond_to? を defined? が聞くとき、Warning[:deprecated] が false なら非推奨の警告を組み立てない（受け手の #to_s も呼ばない）（11/24）
class R1124
  def to_s = (puts "to_s called"; "R")
end
o = R1124.new
def o.respond_to?(n) = false
Warning[:deprecated] = false
p defined?(o.zz)
p o.respond_to?(:zz)
# 「respond_to? is defined here」は Warning[:deprecated] に関わらず Warning.warn へ（category :deprecated、標準の Warning.warn が捨てる）
$VERBOSE = true
def Warning.warn(m, **) = puts(m.sub(/\A.*\//, ""))
p defined?(o.zz)
Array(o)
