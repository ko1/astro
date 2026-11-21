t = ->(e) { begin; e.dup; :ok; rescue => x; [x.class, x.message]; end }
tc = ->(e) { begin; e.clone; :ok; rescue => x; x.class; end }
e = [1, 2].each; e.next; p [:next, t[e], tc[e]]
e.next; p [:next2, t[e]]
(e.next rescue 0); p [:stopped, t[e]]
p e.dup.next
e.rewind; p [:rewound, t[e]]
e = [1].each; e.peek; p [:peek, t[e]]
e.rewind; p [:peek_rewound, t[e]]
e = [5, 6].each; e.peek_values; p [:peek_values, t[e]]
e = [1, 2].cycle; e.next; p [:cycle, t[e]]
e = [].each; (e.next rescue 0); p [:empty, t[e]]
e = [1].each; e.next; (e.peek rescue 0); p [:peekstop, t[e]]
e = [1, 2].each; p [:fresh, t[e]]
e = [1, 2].map; e.next; p [:map, t[e]]
e = Enumerator.new { |y| y << 1; y << 2 }; e.next; p [:gen, t[e]]
e = (1..3).each_slice(2); e.next; p [:slice, t[e]]
p Enumerator.instance_methods(false).grep(/__/).sort == [].sort ? :nohidden : :hidden_visible
