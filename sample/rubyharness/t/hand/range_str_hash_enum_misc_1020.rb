# Mutex#dup is a fresh lock; Enumerator#inspect prints a trailing Symbol-keyed Hash as keywords; a String range whose
# begin is past its end holds nothing ("9".."10" counts as numbers); Hash#each & co. without a block see later keys;
# File::Stat.allocate is uninitialized; a module's alias falling back to Object warns, a module's `private :class`
# can't be aliased; sprintf notices its argument Array resized (also for a format past 1 KB); a Proc's return out of
# a lambda (made by #lambda) that already returned is a LocalJumpError
m = Thread::Mutex.new; m.instance_variable_set(:@a, 1); m.lock
d = m.dup; p d.equal?(m), d.locked?, d.instance_variable_get(:@a), d.lock.locked?, m.owned?

p (0..10).each_with_object(a: 1), (0..10).each_with_object({}), (0..10).each_with_object({"x" => 1}),
  (0..10).each_with_object({"a b": 1, c: 2}), [1].to_enum(:foo, 1, k: 2), [1].to_enum(:foo, {})

p ("z".."a").include?("a"), ("z".."a").include?("z"), ("b".."a").include?("a"), ("a"..."a").include?("a"),
  ("a".."a").include?("a"), ("aa".."az").include?("ab"), ("9".."10").include?("9"), ("10".."9").include?("10"),
  ("A".."z").include?("_"), ("zz".."aa") === "zz"

h = {a: 1, b: 2}
es = %i[each each_pair each_key each_value].map { |k| h.send(k) }
h[:c] = 3
p es.map(&:size), es.map(&:to_a), h.each.next, h.each_key.with_index.to_a

a = File::Stat.allocate
p((a.size rescue $!), (a.readable? rescue $!), a.inspect, File.stat("/").directory?)

[Module.new { private :class }, Module.new { prepend Module.new { private :class } }].each do |mod|
  p((mod.alias_method :xyz, :class rescue $!.message.sub(/0x\h+/, "")))
end
begin; Class.new.alias_method :x, :nope; rescue NameError => e; p e.message.sub(/0x\h+/, ""); end
$stderr = $stdout
Warning[:deprecated] = true
module AliasFb1020; alias orig_to_s to_s; end
Warning[:deprecated] = false
$stderr = STDERR

ary = [Object.new, *Array.new(999) { "x" }]
ary[0].define_singleton_method(:to_s) { ary.replace([]); "X" }
p((("%s" * 1000) % ary rescue $!))
a2 = [1, 2]; o2 = Object.new; o2.define_singleton_method(:to_s) { a2 << 3; "Y" }; a2[0] = o2
p((("%s %s" % a2) rescue $!))
o5 = Object.new; def o5.to_s = "Q"
p (("%s" * 600) % ([o5] * 600)).size, "%s-%d" % ["a", 3]

o = Object.new
def o.b = lambda { Proc.new { return :b } }.call.call
def o.d = lambda { Proc.new { return :d }.call; :after }.call
def o.f; pr = nil; lambda { pr = Proc.new { return :f } }.call; pr.call; end
p((o.b rescue $!.class), o.d, (o.f rescue $!.class))
