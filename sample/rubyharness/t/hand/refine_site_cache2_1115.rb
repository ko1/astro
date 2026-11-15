# a send site under `using` that remembers "no refinement for this class" calls the method the short way (EXPERIMENT REFIC)
module RA
  refine(Integer) { def dbl = self * 2 }
end
module RB
  refine(String) { def yell = upcase + "!" }
end
using RA

class K
  attr_reader :v
  def initialize(v) = @v = v
  def plus(x) = @v + x
  def m_backref(s) = (s =~ /(b+)/; $1)
  def raiser(x) = raise(ArgumentError, "bad #{x}")
  def deep(n) = n == 0 ? 0 : 1 + deep(n - 1)
  def ret_blk = [1, 2, 3].each { |x| return x * 10 if x == 2 }
  def uses_ref(x) = x.dbl
  def two(a, b) = [a, b]
end
def before_rb(k) = k.plus(1)

def call_plus(k, x) = k.plus(x)
def call_v(k) = k.v
def call_br(k, s) = k.m_backref(s)
def call_raise(k, x) = k.raiser(x)
def call_deep(k, n) = k.deep(n)
def call_ret(k) = k.ret_blk
def call_ref(k, x) = k.uses_ref(x)
def call_two(k, *a) = k.two(*a)
def call_size(o) = o.size
def call_v1(k) = k.v(1)

k = K.new(5)
r = []
4.times do |i|
  r << call_plus(k, i) << call_v(k) << call_br(k, "abbbc") << $~.inspect << call_ret(k) << call_ref(k, i) << call_size([1] * i)
  r << (call_raise(k, i) rescue [$!.class, $!.message, $!.backtrace[0][/\d+:in.*/]])
  r << (call_two(k, 1) rescue [$!.class, $!.message])
  r << (call_v1(k) rescue [$!.class, $!.message])
  r << (call_size(nil) rescue $!.class)
end
p r
p call_deep(k, 500)
begin
  call_deep(k, 10_000_000)
rescue SystemStackError => e
  p e.class
end
"zzz" =~ /z/
p call_br(k, "xbx"), $~[0]

# a method from another file whose own `using RA` built an equal set: the callee still sees RA, and not RB (activated later in this file)
require "tmpdir"
Dir.mktmpdir do |d|
  f = File.join(d, "refic_other.rb")
  File.write(f, "using RA\nclass L\n  def run(x) = [x.dbl, (x.to_s.yell rescue :no_yell)]\n  def deep(n) = n == 0 ? 0.dbl : 1 + deep(n - 1)\nend\n")
  load f
end
def call_run(l, x) = l.run(x)
def call_ldeep(l, n) = l.deep(n)
l = L.new
p 4.times.map { |i| call_run(l, i) }, call_ldeep(l, 50)

using RB
def after_rb(k) = k.plus(2)
def call_yell(s) = s.yell
4.times { r = [before_rb(k), after_rb(k), call_yell("a"), call_ref(k, 3)] }
p r
class K
  def plus(x) = @v * 100 + x
end
p before_rb(k), after_rb(k), call_plus(k, 1)
module RA
  refine(K) { def plus(x) = :refined_plus }
end
p before_rb(k), after_rb(k), call_plus(k, 1)

