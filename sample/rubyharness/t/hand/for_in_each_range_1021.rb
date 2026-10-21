# for-in drives #each as a block (order of yields) and counts an Integer range without an Array; endless ranges stop on break.
class E
  include Enumerable
  def each
    3.times { |i| puts "yield #{i}"; yield i }
  end
end
for x in E.new
  puts "body #{x}"
  break if x == 1
end
p x
for a, b in [[1, 2], [3, 4]]; p [a, b]; end
for i in 1..Float::INFINITY; break if i > 2; end; p i
e = Enumerator.new { |y| y << 1; y << 2 }
for v in e; p v; end
