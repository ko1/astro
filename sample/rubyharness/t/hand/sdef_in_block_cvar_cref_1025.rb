# @@var in `def self.m` / `def m` written in a Class.new block inside a method: the lexical class (minitest other_runner)
class Base; def self.run = (before; new.t); end
class TestR
  def mk
    Class.new(Base) do
      def self.before = (@@foo = 1)
      def t = @@foo
    end
  end
  def go = mk.run
end
p TestR.new.go, TestR.class_variables
k = TestR.new.mk
p k.run
