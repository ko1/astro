# a cloned class's copied methods keep the source's cref (@@vars), const_set's redefinition warning has positions
$stderr = $stdout
class Gods
  K = :gods
  @@rule = "Cronus"
  def k = K
  def r = @@rule
end
Zeus = Gods.clone
class Zeus
  def r5 = @@rule
end
Zeus.const_set(:K, :zeus)
Zeus.class_variable_set(:@@rule, "Athena")
p Zeus.new.k, Zeus.new.r, Zeus.new.r5, Gods.new.r
p Gods.class_variable_get(:@@rule), Zeus.class_variable_get(:@@rule)
module M; end; m = M
m.const_set(:A, 1)
m.const_set(:A, 2)
