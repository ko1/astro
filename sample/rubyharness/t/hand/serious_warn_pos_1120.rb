$VERBOSE = false
class A1; attr_reader :object_id; end
class A2; attr_accessor :__send__; end
class A3; attr_writer :object_id; end
class A4; attr :__id__; end
class A5; define_method(:object_id) { 1 }; end
class A6; def initialize = 1; attr_reader :initialize; end
o = Object.new; def o.object_id = 3
class A9; def __send__ = 1; def __id__ = 2; def object_id = 3; end
class A10; attr_reader :instance_eval; def method_missing = 1; end
class B1
  def object_id
    1
  end
  attr_accessor :a,
    :object_id
end
o2 = Object.new
def o2.__id__
  2
end
class B2 < BasicObject; def object_id = 1; attr_reader :object_id; end
