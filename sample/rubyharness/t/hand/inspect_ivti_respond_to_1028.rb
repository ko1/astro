# Object#inspect asks an overridden #respond_to? about #instance_variables_to_inspect (rb_check_funcall)
class Log
  def initialize; @a = 1; @b = 2; end
  def respond_to?(m, priv = false) = ($log << [m, priv]; super)
end
$log = []
Log.new.inspect
p $log
class Hide
  def initialize; @a = 1; @b = 2; end
  def respond_to?(m, priv = false) = m == :instance_variables_to_inspect ? false : super
  private def instance_variables_to_inspect = [:@a]
end
p Hide.new.inspect.sub(/0x\h+/, "X")
class Show
  def initialize; @a = 1; @b = 2; end
  private def instance_variables_to_inspect = [:@b]
end
p Show.new.inspect.sub(/0x\h+/, "X")
class Boom
  def initialize; @a = 1; end
  def respond_to?(m, priv = false) = raise("no #{m}")
end
p (begin; Boom.new.inspect; rescue => e; e.message; end)
