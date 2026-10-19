# "may cause serious problems" for def / define_method / attr / alias / remove_method; lambda(&b); Proc#hash
module Warning
  def self.warn(msg, **) = puts(msg.sub(/\A.*?warning: /, "warning: "))
end
$VERBOSE = false
def (Object.new).object_id; end
Class.new.define_method(:__send__) {}
Class.new.attr_reader(:__id__)
Class.new { def foo; end; alias object_id foo }
Class.new { def foo; end; alias_method :__id__, :foo }
begin; Class.new.instance_eval { remove_method(:object_id) }; rescue NameError; p :ok; end
begin; Class.new.instance_eval { remove_method(:initialize) }; rescue NameError; p :ok; end
class BO < BasicObject; def object_id; 1; end; end
puts :after_basic_object

def h(&b) = lambda(&b)
begin; h {}; p :no_error; rescue ArgumentError => e; p e.message; end
def m(&b) = [proc(&b), proc(&b)]
x = m {}
p x[0].equal?(x[1]), x[0] == x[1]

def cap(&b) = b
def mk = Array.new(20) { cap { :foo } }
p mk.map(&:hash).uniq.size > 10
pr = proc {}
p pr.hash == pr.dup.hash
