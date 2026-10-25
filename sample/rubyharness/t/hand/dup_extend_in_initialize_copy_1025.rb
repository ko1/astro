# dup / clone of an extended object: a module #initialize_copy extends the copy with stays (nokogiri NodeSet) (2026-10-25).
module M1; end; module M2; end
class Q; def initialize_copy(o) = extend(M2); end
q = Q.new.extend(M1)
d = q.dup
p d.is_a?(M1), d.is_a?(M2), d.class
q2 = Q.new; d2 = q2.dup; p d2.is_a?(M2)
c = q.clone; p c.is_a?(M1), c.is_a?(M2)
