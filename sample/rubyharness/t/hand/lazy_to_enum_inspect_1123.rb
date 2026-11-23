# Lazy#to_enum / enum_for の inspect は受け手と _enumerable_<meth>（CRuby lazy_use_super_method）
l = (1..5).lazy
%i[take_while drop_while map collect select filter_map reject zip take drop uniq with_index each_with_index each_slice foo].each do |m|
  p l.to_enum(m)
end
p l.to_enum, l.enum_for(:take_while) { 3 }, l.to_enum(:each_slice, 2), l.to_enum(:grep, Integer)
p l.to_enum(:take_while).size, l.enum_for(:map) { 7 }.size
p l.to_enum(:take_while).each { |x| x < 3 }
p l.to_enum(:map).each { |x| x * 2 }
p l.to_enum(:each_slice, 2).to_a, l.to_enum(:with_index).to_a
p l.map { _1 * 2 }.to_enum(:select)
