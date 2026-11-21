class Object; alias_method :__ps, :public_send; end
class C
  def m = 1
  def pm(a, b = 2) = [a, b]
  private def priv = 3
  undef_method :public_send
end
o = C.new
p o.__ps(:m)
p o.__ps("pm", 5)
p((o.__ps(:priv) rescue [$!.class, $!.message]))
p((o.public_send(:m) rescue $!.class))
alias_method :__s, :send rescue nil
class D; undef_method :send; end
p D.new.__send__(:class)
