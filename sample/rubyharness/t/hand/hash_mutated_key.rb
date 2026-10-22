# A key mutated after insertion hashes differently, so the entry becomes
# unreachable (CRuby buckets by #hash at store time).
# CRuby's small Hash compares a 1-byte hash hint, so a mutated key collides about 1 time in 256 with the per-process
# hash seed (10/22: CRuby gave the other answer 4 times in 600 runs). Each mutated-key case is therefore run 64 times
# with distinct keys and the answer is "almost always unreachable".
N = 64
mostly = ->(results) { results.count(true) >= N - 8 }

r = N.times.map do |i|
  memo = {}
  o = { a: i, only: ["x#{i}"] }
  memo[o] ||= "PHASE1"
  o.delete(:only)
  lost = memo[o].nil?
  memo[o] ||= "PHASE2"
  lost && memo.size == 2 && memo.values.sort == ["PHASE1", "PHASE2"]
end
p mostly.(r)

r = N.times.map do |i|
  a = [i, 2]
  h = { a => :v }
  ok = h[a] == :v
  a << 3
  lost = h[a].nil? && h[[i, 2]].nil?
  a.pop
  ok && lost && h[a] == :v   # back to the stored content: found again
end
p mostly.(r)

# a key that never changes is still found
k = { x: 1 }
g = { k => :ok }
p g[k], g[{ x: 1 }]

# user object whose #hash follows mutable state
class MK
  attr_accessor :n
  def initialize(n) = @n = n
  def hash = @n.hash
  def eql?(o) = o.is_a?(MK) && o.n == @n
end
r = N.times.map do |i|
  m = MK.new(i * 2)
  t = { m => :one }
  ok = t[m] == :one
  m.n = i * 2 + 1
  lost = t[m].nil?
  t[m] = :two
  ok && lost && t.size == 2 && t.values.sort_by(&:to_s) == [:one, :two]
end
p mostly.(r)
