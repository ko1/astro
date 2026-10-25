# Methods a user names public / private / marshal_dump / included … are public; only the core ones read as private (2026-10-25).
class Y
  def marshal_dump = 1
  def marshal_load(x) = 1
  def method_added(x) = 1
  def included(x) = 1
  def inherited(x) = 1
  def public = 1
  def private = 1
  def protected = 1
  def module_function = 1
  def const_added(x) = 1
  def extend_object(x) = 1
end
p Y.public_instance_methods(false).sort, Y.private_instance_methods(false).sort
module Z; def self.included(b) = 1; def self.extended(b) = 1; end
p Z.singleton_class.public_instance_methods(false).sort, Z.singleton_class.private_instance_methods(false).sort
p Module.private_instance_methods.include?(:public), Module.public_instance_methods.include?(:public), Class.private_instance_methods(true).include?(:inherited), Object.private_instance_methods.include?(:marshal_dump)
p Rational.private_instance_methods(false).sort, Time.private_instance_methods(false).include?(:marshal_dump)
