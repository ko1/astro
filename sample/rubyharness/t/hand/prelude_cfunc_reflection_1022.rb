# Prelude methods that are C methods in CRuby look like C methods to reflection (prelude/cfunc_sigs.rb):
# nameless #parameters from CRuby's arity, #source_location nil, #inspect with _ / *.
sigs = %w[Class#clone Complex#to_s Dir.home Encoding.find Enumerable#count Enumerable#filter_map Enumerable#map Enumerable#reject Enumerable#to_a Enumerator#next_values Enumerator::Lazy#compact Enumerator::Lazy#grep_v Enumerator::Lazy#to_enum Fiber.schedule File.blockdev? File.setgid? Float#phase IO#binmode IO#timeout= Kernel#caller_locations Kernel#trace_var Kernel.spawn Module#autoload Module.constants Numeric#div Numeric#polar ObjectSpace.count_objects Process.clock_getres Process.getpgid Process.maxgroups Process.uid Random.srand Regexp.try_convert ]
sigs.each do |s|
  mod, sep, name = s.partition(/[#.]/).then { |a, b, c| [Object.const_get(a), b, c] }
  m = sep == "#" ? mod.instance_method(name) : mod.method(name)
  p [s, m.parameters, m.arity, m.source_location]
end
p method(:putc), method(:putc).parameters, method(:putc).source_location
