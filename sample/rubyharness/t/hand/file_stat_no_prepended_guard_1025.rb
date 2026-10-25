# File::Stat carries no prepended module (rspec any_instance stubs refuse those: dry-logger); only .allocate is guarded
p File::Stat.ancestors.first(2), File.stat(".").singleton_class.ancestors[1]
p File::Stat.new(".").directory?
a = File::Stat.allocate
p((a.size rescue [$!.class, $!.message]))
p a.inspect, a.class
a.send(:initialize, "."); p a.directory?
p File::Stat.instance_method(:mtime).owner
