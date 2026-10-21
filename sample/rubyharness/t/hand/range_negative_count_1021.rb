# Range#first / #max / #min with a negative count: range_first's / range_max's own wording, #take keeps Enumerable's.
['(1..).first(-1)', '("a".."c").first(-1)', '(1.0..2.0).first(-1)', '(1..5).first(-1)', '(1..).max(-1)',
 '("a".."c").max(-1)', '(..5).max(-1)', '(1..5).max(-1)', '(1..5).min(-1)', '(1..5).take(-1)', '(1..).take(-1)',
 '(1..5).first(2)', '(1..).first(3)', '("a"..).first(2)', '(1..5).max(2)', '("a".."c").max(2)'].each do |e|
  r = begin; eval(e); rescue => x; [x.class, x.message]; end
  puts "#{e} => #{r.inspect}"
end
