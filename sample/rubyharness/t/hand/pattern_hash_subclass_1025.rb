# Hash pattern on a Hash subclass asks its own #key? / #[] (AS HashWithIndifferentAccess) (2026-10-25).
class IH < Hash
  def key?(k) = super(k.to_s)
  def [](k) = super(k.to_s)
  def fetch(k, *a) = super(k.to_s, *a)
end
h = IH.new; h["foo"] = "fighters"
p(case h; in {foo: /fight/} then :ok; else :ng; end)
p((h in {foo: String}))
class DK; def deconstruct_keys(keys) = (p keys; {foo: 1}); end
p(case DK.new; in {foo: 1} then :ok; end)
