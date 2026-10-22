# CRuby makes a String / Array / Hash copy's content in #initialize_copy (rb_*_replace): a user's
# #initialize_copy / #initialize_dup / #initialize_clone stands in for it (String#dup alone does not call it).
# An Encoding cannot be copied, and Marshal keeps it the same object.  Complex.convert / Rational.convert are the
# private class methods Kernel#Complex / #Rational stand on.  A kept prelude block (Enumerable#first's) breaking later
# is CRuby's "unexpected break".
require "rbconfig"
p [Array, String, Hash].map { _1.private_instance_methods(false).include?(:initialize_copy) }
obj = Object.new
class << obj
  attr_accessor :hash_calls
  def hash = (@hash_calls += 1; super)
end
obj.hash_calls = 0
h = {obj => 42}
Class.new(Hash) { def initialize_copy(o) = super(o) }
h.dup
p obj.hash_calls
class MyA < Array; def initialize_copy(o) = (super; push(:copied)); end
p MyA[1, 2].dup, MyA[1].clone.class
class MyS < String; def initialize_dup(o) = (super; self << "!"); end
p MyS.new("x").dup
module NoCopy; def initialize_copy(*) = nil; end
class Hash; prepend NoCopy; end
p({b: 2}.dup)
class Array; undef initialize_copy; def initialize_copy(*); end; end
p [1, 2, 3].clone, [1, 2, 3].dup, [1, 2, 3, 4][1..-2].clone
class String; undef initialize_copy; def initialize_copy(*); end; end
p "abc".dup, "abc".clone, "abc".clone.encoding

e = Encoding::UTF_8
p((e.dup rescue $!), (e.clone rescue $!))
p Marshal.dump(e), Encoding.list.all? { |x| Marshal.load(Marshal.dump(x)).equal?(x) }
class CS < Complex; end
p CS.__send__(:convert, 1), Complex.send(:convert, "1+2i"), Rational.send(:convert, 1, 3), Complex.respond_to?(:convert)
p((Complex.send(:convert) rescue $!.message))

src = <<~RUBY
  empty = Object.new
  class << empty
    attr_reader :block
    include Enumerable
    def each(&block) = (@block = block; self)
  end
  empty.first
  empty.block.call
RUBY
out = IO.popen([RbConfig.ruby, "-e", src, err: [:child, :out]], &:read)
p out.include?("unexpected break (LocalJumpError)")
