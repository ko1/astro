# A module body in a top-level eval(String) is the named module: its methods read constants lexically, not through
# self (rubygems' Kernel#require is eval'd this way; a require inside a class with its own File found that File) (2026-10-24).
eval <<~'SRC', nil, "<internal:eval_toplevel_module_body>"
  module Kernel
    def etm_blk(x) = [1].map { File }.first
    def etm_direct(x) = File
  end
  module ETM
    V = :etm
    def self.v = V
    class Inner
      def v = V
    end
  end
SRC
module A
  class File; end
  V = :a
  p etm_blk(1).inspect, etm_direct(1).inspect, ETM.v, ETM::Inner.new.v
end
m = Module.new
m.module_eval("module M2; W = 1; def self.w = W; end")
p m::M2.w
