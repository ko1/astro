# Kernel#test(?G) agrees with File.grpowned? (supplementary groups count); ObjectSpace.dump carries "slot_size".
require "objspace"
f = __FILE__
p test(?G, f) == File.grpowned?(f), test(?G, "/nonexistent_1021")
g = (Process.groups - [Process.egid]).last
p g.nil? || File.stat(f).gid != g || test(?G, f)
path = File.expand_path("/a" * 25)
slot = Integer(ObjectSpace.dump(path)[/"slot_size":(\d+)/, 1])
p slot.positive?, ObjectSpace.memsize_of(path) <= (path.bytesize + 1) * 2 + slot
p ObjectSpace.dump(Object.new).include?('"slot_size":')
