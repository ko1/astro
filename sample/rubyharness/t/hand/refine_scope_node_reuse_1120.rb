# The per-block refinement scope and the per-block eval definee are keyed by the block's node.
# Throwaway evals come and go (their nodes are freed, addresses reused); a live block keeps its row, a new one gets no stale row.
module KeepRef
  refine(String) { def kr_tag = "kept:" + self }
end
class KeepUser
  using KeepRef
  define_method(:tag) { |s| [s].map { |x| x.kr_tag }.first }
  BLK = proc { |s| s.kr_tag }
end
k = KeepUser.new
holder = Object.new
recv = Class.new { def run(&b) = (@b = b); def call = @b.call }.new
holder.instance_eval { recv.run { def from_blk = :holder_def } }

res = []
30.times do |i|
  200.times do |j|
    eval("module TmpRef#{j % 7}; refine(String) { def tmp_tag = :tmp }; end")
    eval("o = Object.new; r = Class.new { def run(&b) = b.call }.new; o.instance_eval { r.run { def tmp_def = 1 } }")
    eval("m = Module.new { refine(Integer) { def tmp_i = 1 } }; Class.new { using m; define_method(:q) { 1.tmp_i } }.new.q")
    (0..6).each { |n| Object.send(:remove_const, :"TmpRef#{n}") if Object.const_defined?(:"TmpRef#{n}") } if j % 50 == 49
  end
  GC.start
  # a fresh block in a fresh eval sees no refinement and no definee of a dead one
  res << eval("begin; [1].map { 'a'.tmp_tag }; rescue NoMethodError; :none; end")
  res << eval("begin; [1].map { 1.tmp_i }; rescue NoMethodError; :none; end")
  res << k.tag("a") << KeepUser::BLK.call("b")
end
p res.uniq
recv.call
p holder.from_blk
p holder.singleton_methods
p Object.new.respond_to?(:tmp_def), Object.method_defined?(:tmp_def), Object.private_method_defined?(:tmp_def)
