# Integer#upto / #downto（新しい master は numeric.rb の `until from > to`）: NaN の終端は止まらず（break で抜ける）、利用者が Integer#> / #< を nil を返すように再定義すると ArgumentError「comparison of Integer with X failed: comparator returned nil」（test_integer、11/24）
a = []; 1.upto(Float::NAN) { |x| a << x; break if a.size == 3 }; p a
a = []; 5.downto(Float::NAN) { |x| a << x; break if a.size == 3 }; p a
p 1.upto(3).to_a, 3.downto(1).to_a, 1.upto(3.5).to_a, 1.upto(Float::INFINITY).first(2), 1.downto(-Float::INFINITY).first(2)
p((1.upto(Float::NAN).first(2) rescue $!.class))
pid = fork do
  $VERBOSE = nil
  class Integer; def >(o) = nil; def <(o) = nil; end
  [-> { 1.upto(3.5) {} }, -> { (2**64).upto(2**64 + 1) {} }, -> { 3.downto(1.5) {} }, -> { 1.upto(3) {} }].each do |pr|
    begin; pr.call; p :ok; rescue ArgumentError => e; p e.message; end
  end
end
Process.wait(pid)
