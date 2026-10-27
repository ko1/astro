# sprockets (2026-10-27, 10): instance_eval(String) in a method of a compact `class Outer::Proc1` searches Proc1 and
# then the top level (where the body was written), not Outer; a compact body inside `module X` still sees X
module Sass; end
module Outer
  module Sass; end
  Y = :outer
  class Ctx; end
end
class Outer::Proc1
  def run(ctx) = ctx.instance_eval("Sass")
  def bind(ctx) = ctx.instance_eval("binding")
  def plain = Sass
  def blk(ctx) = ctx.instance_eval { Sass }
end
pr = Outer::Proc1.new
p [pr.run(Outer::Ctx.new), pr.plain, pr.blk(Outer::Ctx.new)]
p eval("Sass", pr.bind(Outer::Ctx.new))
module Outer
  class Proc2
    def run(ctx) = ctx.instance_eval("[Sass, Y]")
  end
end
p Outer::Proc2.new.run(Outer::Ctx.new)
module KzX
  Y = :x
  class Outer::Proc3
    def y = Y
    def ey(ctx) = ctx.instance_eval("Y")
  end
end
p [Outer::Proc3.new.y, Outer::Proc3.new.ey(Object.new)]
class Outer::Proc1
  def again = Sass
end
p Outer::Proc1.new.again
