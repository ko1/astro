# Kernel#BigDecimal is private (a module_function), as CRuby's: not in public_instance_methods (railties' initializable_test)
require 'bigdecimal'
p Kernel.private_instance_methods.include?(:BigDecimal), Array.public_instance_methods.include?(:BigDecimal)
p BigDecimal("1.5"), Kernel.BigDecimal("2"), 1.respond_to?(:BigDecimal), (Object.new.BigDecimal(1) rescue $!.class)
