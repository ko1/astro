# CRuby 4.0 dropped the to_set(klass, *args) form; the builtin Array/Hash/Range
# #to_set are C methods, so only the generic Enumerable one is needed here.
module Enumerable
  def to_set(&blk)
    Set.new(self, &blk)
  end
end

# Set#divide — partition into subsets.  1-arg block groups by its return value;
# 2-arg block forms connected components (a,b related iff func(a,b) && func(b,a)).
class Set
  # flatten nested Sets into a new Set; recursion raises ArgumentError.
  def flatten
    __flatten([])
  end
  def __flatten(seen)
    raise ArgumentError, "tried to flatten recursive Set" if seen.any? { |s| s.equal?(self) }
    seen.push(self)
    r = __same_kind
    each { |e| e.is_a?(Set) ? e.send(:__flatten, seen).each { |x| r << x } : (r << e) }
    seen.pop
    r
  end
  private :__flatten
  # an empty Set of self's class that compares as self does (Ruby 4.1 results keep compare_by_identity)
  def __same_kind
    r = self.class.new
    r.compare_by_identity if compare_by_identity?
    r
  end
  private :__same_kind
  # CRuby's rb_check_frozen on a Set (the C Set methods check inside)
  private def __check_frozen
    raise FrozenError.new("can't modify frozen #{self.class}: #{inspect}", receiver: self) if frozen?
  end
  # subtract — remove every element of the enumerable in place, returning self.
  def subtract(enum)
    __check_frozen
    raise ArgumentError, "value must be enumerable" unless Kernel.__resp(enum, :each)
    enum.each { |x| delete(x) }
    self
  end
  # in-place filters: drop each member as it is visited (the position is tracked by hand).
  def delete_if; return to_enum(:delete_if) { size } unless block_given?; __check_frozen; i = 0; each { |x| yield(x) ? __delete_at(i) : (i += 1) }; self; end   # drop at once (CRuby): a later add of a dropped member is then new
  def keep_if; return to_enum(:keep_if) { size } unless block_given?; __check_frozen; i = 0; each { |x| yield(x) ? (i += 1) : __delete_at(i) }; self; end
  def reject!; return to_enum(:reject!) { size } unless block_given?; n = size; delete_if { |x| yield(x) }; size == n ? nil : self; end
  def select!; return to_enum(:select!) { size } unless block_given?; n = size; keep_if { |x| yield(x) }; size == n ? nil : self; end
  alias filter! select!                    # CRuby: #filter! is the same UnboundMethod as #select!
  def collect!; return to_enum(:collect!) { size } unless block_given?; __check_frozen; set = __same_kind; each { |o| set << yield(o) }; replace(set); end   # CRuby's own shape: the block runs inside #each (iter_lev), so add / replace / reset / clear in it answer as there
  alias map! collect!                      # CRuby: #map! and #collect! share one UnboundMethod
  # the members an enumerable operand yields, driven by `meth` (each_entry / each) the way CRuby's set_i does
  def self.__enum_to_a(o, meth); a = []; o.__send__(meth) { |*x| a << (x.size <= 1 ? x[0] : x) }; a; end
  private_class_method :__enum_to_a
  SET_EACH__ = Set.instance_method(:each)
  SET_TO_A__ = Set.instance_method(:to_a)
  private_constant :SET_EACH__, :SET_TO_A__
  # classify / divide / replace walk the table (CRuby's set_iter), not a subclass's own #each
  def classify; return to_enum(:classify) { size } unless block_given?; h = {}; SET_EACH__.bind_call(self) { |e| k = yield(e); (h[k] ||= __same_kind) << e }; h; end
  # replace self's contents with the given enumerable's, in place.
  def replace(enum)
    __check_frozen
    raise ArgumentError, "value must be enumerable" unless enum.respond_to?(:each)
    return self if enum.equal?(self)                   # clearing first would empty the source too
    raise RuntimeError, "cannot replace set during iteration" if __iterating?
    clear
    if enum.is_a?(Set)                                 # CRuby: the argument's compare_by_identity comes along
      if enum.compare_by_identity? then compare_by_identity
      elsif compare_by_identity? then __set_unidentity
      end
    end
    if enum.is_a?(Set) then SET_EACH__.bind_call(enum) { |x| self << x } else enum.each { |x| self << x } end
    self
  end
  def flatten!
    return nil unless any? { |e| e.is_a?(Set) }   # nothing nested: unchanged (keeps compare_by_identity)
    replace(flatten)
    self
  end
  def divide(&func)
    return to_enum(:divide) { size } unless block_given?
    if func.arity == 2
      # Connected components of the directed graph u->v where func(u,v) is truthy.
      # CRuby 4.0 calls the block once for every ordered pair of *distinct*
      # elements; the groups are its strongly-connected components.
      els = SET_TO_A__.bind_call(self)
      adj = Array.new(els.size) { [] }
      els.each_with_index do |u, i|
        els.each_with_index { |v, j| adj[i] << j if i != j && func.call(u, v) }
      end
      idx = Array.new(els.size, nil); low = Array.new(els.size, 0)
      on_stack = Array.new(els.size, false); stack = []; counter = 0; comps = []
      strongconnect = lambda do |v|
        idx[v] = counter; low[v] = counter; counter += 1
        stack.push(v); on_stack[v] = true
        adj[v].each do |w|
          if idx[w].nil?
            strongconnect.call(w); low[v] = low[v] < low[w] ? low[v] : low[w]
          elsif on_stack[w]
            low[v] = low[v] < idx[w] ? low[v] : idx[w]
          end
        end
        if low[v] == idx[v]
          comp = []
          loop do
            w = stack.pop; on_stack[w] = false; comp << els[w]
            break if w == v
          end
          comps << comp.reverse
        end
      end
      els.each_index { |i| strongconnect.call(i) if idx[i].nil? }
      Set.new(comps.map { |g| __same_kind.merge(g) })   # set_alloc_with_size(rb_cSet): a plain Set
    else
      groups = {}
      SET_EACH__.bind_call(self) do |e|
        k = func.call(e)
        groups[k] = [] unless groups.key?(k)
        groups[k] << e
      end
      Set.new(groups.values.map { |g| __same_kind.merge(g) })
    end
  end
  # to_set with a block builds a new Set of the block's results; a Set subclass converts.
  def to_set(&blk)
    return self if !blk && instance_of?(Set)
    Set.new(self, &blk)
  end
  alias eql? ==                             # CRuby: #eql? is the same UnboundMethod as #==
  # pp hook for a self-referencing Set: the elements are elided, not re-entered.
  def pretty_print_cycle(q)
    q.text(empty? ? "Set[]" : "Set[...]")
  end
end

# Set::CoreSet: a Set subclass without the compatibility layer (CRuby 4.1); its subclasses inspect as Sub[a, b]
class Set
  CoreSet = Class.new(self)
  # set_s_inherited: a direct subclass gets the pre-4.0 compatibility layer
  private_class_method def self.inherited(sub)
    super
    return unless equal?(::Set)
    require "set/subclass_compatible"
    unless SubclassCompatible.const_defined?(:ENUM_FROM_EACH__, false)   # koruby's Set has C copies of these; CRuby's are Enumerable's (#each)
      SubclassCompatible.const_set(:ENUM_FROM_EACH__, true)
      SubclassCompatible.private_constant(:ENUM_FROM_EACH__)
      %i[collect count detect filter find map minmax reject select sort sum].each do |m|
        SubclassCompatible.define_method(m, ::Enumerable.instance_method(m))
      end
    end
    sub.include(SubclassCompatible)
    sub.extend(SubclassCompatible::ClassMethods)
  end
end
