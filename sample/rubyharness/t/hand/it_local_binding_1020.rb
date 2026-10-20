# Binding: a local variable named `it` (`it = it = "bar"`) is a local, not the implicit parameter `it`
[5].each { it; p((eval("it") rescue $!.class)); p binding.local_variables, binding.implicit_parameters, (binding.local_variable_get(:it) rescue $!.class), binding.implicit_parameter_get(:it) }
"foo".tap { it = it = "bar"; p binding.implicit_parameters, binding.local_variables, binding.local_variable_get(:it), (binding.implicit_parameter_get(:it) rescue $!.class), binding.implicit_parameter_defined?(:it), binding.local_variable_defined?(:it) }
[1].each { _1; p binding.local_variables, binding.implicit_parameters }
def m1020; it = 3; [1].each { it; p binding.local_variables, binding.implicit_parameters, binding.local_variable_get(:it) }; end; m1020
def n1020; [1].each { it; [2].each { p binding.implicit_parameters, binding.local_variables } }; end; n1020
"foo".tap do
  it or raise
  it = it = "bar"
  p binding.implicit_parameters, binding.implicit_parameter_get(:it), binding.implicit_parameter_defined?(:it),
    binding.local_variables, binding.local_variable_get(:it), binding.local_variable_defined?(:it)
end
