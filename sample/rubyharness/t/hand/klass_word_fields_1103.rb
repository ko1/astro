# A builtin's class read from its klass word (2026-11-02): the class an Exception / Enumerator / Method
# takes from its own fields (etype, a user subclass, Lazy, UnboundMethod), also on dup / clone, and a
# C method cached at a site for one class then called on another receiver of the same tag. vs ruby.
class MyErr < StandardError; def hi = :my; end
def kinds(xs) = xs.map { |x| [x.class, x.is_a?(StandardError)] }
es = []
es << (begin; raise "x"; rescue => e; e; end)
es << (begin; Integer("z"); rescue => e; e; end)
es << (begin; raise MyErr; rescue => e; e; end)
es << (begin; [].fetch(3); rescue => e; e; end)
es << (begin; exit 3; rescue SystemExit => e; e; end)
es << (begin; Fiber.new { }.tap(&:resume).resume; rescue => e; e; end)
es << MyErr.new("m") << KeyError.new("k") << Exception.allocate
p kinds(es), kinds(es.map(&:dup)), kinds(es.map(&:clone))
p es[2].hi, es[2].dup.hi, (MyErr.new.hi rescue $!.class)
x = MyErr.new; def x.hi = :sing; p x.hi, x.class, x.singleton_class.superclass, x.dup.hi
l = (1..Float::INFINITY).lazy
p l.class, l.map { _1 * 2 }.class, l.select(&:even?).first(2), l.dup.class, l.eager.class
p [1, 2].each.class, [1, 2].each.lazy.class, Enumerator.new { |y| y << 1 }.lazy.class, loop.lazy.class
g = Enumerator.new { |y| y << 1; y << 2 }; p g.class, g.to_a, g.next, g.class
um = Integer.instance_method(:to_s); bm = 3.method(:to_s)
p um.class, bm.class, um.dup.class, bm.clone.class, bm.unbind.class, um.bind(4).class, um.bind_call(5)
p [um, bm].map(&:arity), [um, bm].map(&:name)
class Integer; def tw = self * 2; end
p [1, 2**70, 3.0.to_i].map(&:tw), [1, 2**70].map { _1.to_s(16) }, [1.5, 1e300 * 10, 2.0**600].map(&:floor).map(&:class)
p [:a, "b", 1, nil, true, 2**80, 1.5, 1e-320].map(&:to_s)
p %i[a b].map(&:size), [:aa, "aa", [1, 2], {k: 1}].map(&:size)
class SS < String; end; class AA < Array; def size = 99; end
p [SS.new("ab"), "cd", AA.new([1]), [1, 2]].map(&:size), [SS.new("x"), "y"].map(&:class)
s = +"abc"; def s.size = 7; p ["abc", s, "abcd"].map(&:size)
class Pt; def initialize(v) = @v = v; end
e1 = Pt.new(1).extend(Comparable); e2 = Pt.new(2).extend(Comparable); p0 = Pt.new(0)
p Marshal.dump(e1), Marshal.dump(e1), Marshal.dump(e2), Marshal.dump(p0), Marshal.dump([p0, e2])
p Marshal.load(Marshal.dump(e2)).singleton_class.include?(Comparable)
p [e1, p0, s, x].map(&:class), [e1, p0, s, x].map { _1.instance_of?(_1.class) }, e1.instance_of?(e1.singleton_class)
p e1.is_a?(e1.singleton_class), p0.is_a?(e1.singleton_class)
