# frozen_string_literal: true
# dogstatsd-ruby (2026-10-28, e/f): GC.stat(:total_allocated_objects) of sprintf (no Array for the operands),
# a String-pattern gsub (its escaped Regexp is reused) and gsub! that replaces nothing (no copy)
def cnt
  GC.start
  c = GC.stat(:total_allocated_objects)
  yield
  GC.stat(:total_allocated_objects) - c
end
s = +"foobar"
r = nil
2.times do
  r = [cnt { 10.times { sprintf("%d", 5) } }, cnt { 10.times { format("x.%s:%d|c", "m", 5) } }, cnt { 10.times { sprintf("abc") } },
       cnt { 10.times { s.gsub!("\n", '\n') } }, cnt { 10.times { s.sub!("z", "y") } }, cnt { 10.times { s.gsub(":", "_") } }]
end
p r
p sprintf("%p %s", [1, 2], [3]), format("%2$s%1$s", "a", "b"), "a.b".gsub(".", "-"), "a.b".sub(".") { $~.regexp }
