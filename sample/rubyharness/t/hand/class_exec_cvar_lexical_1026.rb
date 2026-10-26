class G; end
blk = proc { @@x = 1 }
begin; G.new.instance_exec(&blk); p :ok; rescue => e; p e.class, e.message; end
begin; G.class_exec(&blk); p :ok2; rescue => e; p e.class, e.message; end
module Desc; def self.it(&b) = G.new.instance_exec(&b); end
begin; Desc.it { @@y = 2 }; p :ok3; rescue => e; p e.class, e.message; end
p G.class_variables
class H
  @@k = 1
  def self.go = H.class_exec { @@k += 1 }
  def self.go2 = class_eval { @@k }
end
p H.go, H.go2
class H; [1].each { @@k += 10 }; end
p H.class_variable_get(:@@k)
H.class_eval("@@s = 5"); p H.class_variables.sort
module MM; @@m = 3; def self.r = Class.new { define_method(:q) { @@m } }.new.q; end; p MM.r
