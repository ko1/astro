# Proc subclass names in #to_s (via the class's own #to_s) and its encoding; FrozenError names a named class through a user #to_s (2026-10-18)
class P2 < Proc; def self.to_s = "Pé"; end
class P3 < Proc; end
p proc{}.to_s.encoding, P2.new{}.to_s.encoding, P2.new{}.to_s.include?("Pé"), P3.new{}.to_s.sub(/0x\h+/, "X"), :a.to_proc.inspect.sub(/0x\h+/, "X")
class Named; def self.to_s = "Renamed"; end
p((Named.new.freeze.instance_variable_set(:@a, 1) rescue $!.message.split(":").first))
p((Object.new.clone(freeze: Named.new) rescue $!))
