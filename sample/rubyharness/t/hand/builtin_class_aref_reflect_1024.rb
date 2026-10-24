# Array.[] / Hash.[] / Set.[] are real class methods: respond_to?, #method, singleton_methods see them (grape checks
# `type.respond_to?(:[])` for Set; koruby special-cased the calls with no table entry), and they still build the
# receiver's class, run a subclass's own `def self.[]` / its `super`, and Set.[] runs #initialize
p Array.respond_to?(:[]), Hash.respond_to?(:[]), Set.respond_to?(:[]), Set.method(:[]).owner, Array.singleton_methods.include?(:[])
p Array[1, 2], Hash[1, 2, 3, 4], Hash[[[:a, 1]]], Set[3, 4], Array.public_send(:[], 5), Set.method(:[]).call(1)
class SA < Array; end
class SH < Hash; def self.[](*a) = (r = super; r[:own] = true; r); end
class SS < Set; def initialize(*a) = (@init = true; super); attr_reader :init; end
p SA[1].class, SA[1], SH[:k, 1], SH[:k, 1].class, SS[1, 2].init, SS[1].class
p SA.respond_to?(:[]), SH.method(:[]).owner == SH.singleton_class
