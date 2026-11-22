# a block inside a prelude method (Proc#curry's) has no frame in CRuby, where the method is C: caller_locations / backtrace leave it out
def show = caller_locations(1).first(4).map { |l| "#{File.basename(l.path)}:#{l.lineno}:#{l.label}" }
b = lambda { |x, y, &blk| show }.curry
p b.call(1).call(2)
def r = raise("x")
begin; lambda { |x, y| r }.curry[1][2]; rescue => e; p e.backtrace.first(3).map { _1.sub(/\A.*\//, "") }; end
p lambda { |x, y, z| caller.size }.curry[1][2][3] == lambda { |x, y, z| caller.size }.call(1, 2, 3)
