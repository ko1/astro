# frozen_string_literal: true
# statsd-instrument (2026-10-28, 1): GC.stat(:total_allocated_objects) counts objects, not the payload buffers
# behind an Array / Hash / String (CRuby mallocs those), so a wider array allocates no more than a narrow one
def cnt
  GC.start
  c = GC.stat(:total_allocated_objects)
  yield
  GC.stat(:total_allocated_objects) - c
end
t1 = ["a"]
t8 = %w[a b c d e f g h]
h8 = { a: 1, b: 2, c: 3, d: 4, e: 5, f: 6, g: 7, h: 8, i: 9 }
r = nil
2.times do
  r = [cnt { 10.times { t1.map { |x| x } } }, cnt { 10.times { t8.map { |x| x } } },
       cnt { 10.times { a = t8.map { |x| x }; a.unshift("1") } },
       cnt { 10.times { h8.dup } }, cnt { 10.times { t8.join(",") } }]
end
p r
