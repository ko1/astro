# a Proc made inside eval / binding.eval sees the binding's locals through its #binding (power_assert reads them)
def t
  a, = 0, a
  b = binding
  pr = b.eval "Proc.new {String(a)}"
  p pr.binding.eval('local_variables')
  p((pr.binding.eval('a') rescue $!))
  p pr.binding.local_variable_get(:a) rescue p $!
  p pr.call
end
t
