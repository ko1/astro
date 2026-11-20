# Enumerator::Lazy#inspect shows the name each op was called by; the aliases still run as their op
%i[collect filter find_all collect_concat flat_map map select each_with_index with_index].each do |m|
  e = [1, 2, 3].lazy
  l = m.to_s.include?("index") ? e.public_send(m) : e.public_send(m) { |x| m.to_s.include?("concat") || m == :flat_map ? [x, x] : x.odd? ? x * 10 : nil }
  p [m, l.inspect, l.first(4), l.size]
end
p (1..Float::INFINITY).lazy.collect { _1 * 2 }.filter { _1 % 3 == 0 }.collect_concat { [_1, -_1] }.each_with_index.map { |a, i| [a, i] }.first(4)
p (1..Float::INFINITY).lazy.collect { _1 * 2 }.find_all(&:even?).inspect
%i[collect filter find_all collect_concat].each { |m| begin; [1].lazy.public_send(m); rescue ArgumentError => e; p e.message; end }
p [3, 4].each_with_index.to_a, [3, 4].map.with_index(1).to_a, [5, 6].each.collect { _1 + 1 }
p [1, 2].lazy.collect.class rescue p $!.class
