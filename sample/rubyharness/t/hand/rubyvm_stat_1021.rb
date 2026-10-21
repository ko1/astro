# RubyVM.stat's shape and argument checks; ObjectSpace.count_objects(hash) zeroes the given keys.
p RubyVM.stat.keys, RubyVM.stat.values.all?(Integer), RubyVM.stat(:global_cvar_state).class
h = {}; p RubyVM.stat(h).equal?(h), h.keys.size
[:unknown, 1, "x"].each { |a| RubyVM.stat(a) rescue p [$!.class, $!.message] }
begin; ObjectSpace.count_objects(1); rescue TypeError => e; p e.message; end
h0 = { T_FOO: 1000 }
p ObjectSpace.count_objects(h0).equal?(h0), h0[:T_FOO], ObjectSpace.count_objects.class
