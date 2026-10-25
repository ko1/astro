# @@var in a define_method body: the block's lexical home (the module whose method defined it), even after that method returned
# and when called from an instance_exec (will_paginate's fixture readers in an rspec example)
module FS
  def fixtures(*names)
    @@cache = {}
    names.each { |n| define_method(n) { @@cache[n] ||= n.to_s * 2 } }
  end
end
class G; extend FS; fixtures :a, :b; end
g = G.new
p g.a, g.b, FS.class_variable_get(:@@cache), G.class_variables
module M2; def mk = (@@x = 1; self.class.send(:define_method, :rx) { @@x }); end
class H; include M2; end
H.new.mk; p H.new.rx
class Ex; end
p Ex.new.instance_exec(g) { |o| [o.a, o.b] }
p(Class.new.class_exec { g.a })
