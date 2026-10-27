# papercraft (2026-10-27, 8): the binding of a lambda made inside an eval string sees the locals that string defined
def kz_m
  x0 = 1
  eval("y = 2; ->() { y }")
end
p kz_m.binding.local_variables
p kz_m.binding.local_variable_get(:y)
o = Object.new
l = o.instance_eval("items = [1, 2]\n->() { items }")
p [l.binding.local_variable_defined?(:items), l.binding.local_variable_get(:items)]
def kz_b
  q = 5
  binding
end
l2 = eval("r = q + 1; proc { r }", kz_b)
p [l2.binding.local_variable_defined?(:r), l2.binding.local_variable_defined?(:q), l2.call]
p eval("w = 4; binding").local_variables.include?(:w)
