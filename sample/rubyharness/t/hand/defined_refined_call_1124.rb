# defined?(recv.m) は有効な refinement の公開メソッドも "method"（using の前に定義したメソッドでは nil）（test_defined の test_defined_refined_call_with_using、11/24）
class RC; end
module RM
  refine RC do
    def pub; end
    private
    def priv; end
  end
  def self.cw(x = RC.new) = defined?(x.pub)
  def self.vw(x = RC.new) = x.instance_eval { defined?(priv) }
  using self
  def self.cu(x = RC.new) = defined?(x.pub)
  def self.vu(x = RC.new) = x.instance_eval { defined?(priv) }
  def self.cu2 = (x = RC.new; defined?(x.pub))
  def self.cu3 = defined?(RC.new.pub)
  def self.callu(x = RC.new) = x.pub
end
p RM.cw, RM.vw, RM.cu, RM.vu, RM.cu2, RM.cu3, RM.callu
