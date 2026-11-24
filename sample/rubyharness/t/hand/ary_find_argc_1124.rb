# Array#find / #rfind / #detect の引数の数の検査（0..1、test_array から、11/24）
a = [1, 2, 3]
[:find, :rfind, :detect].each do |m|
  next unless a.respond_to?(m)
  p((a.send(m, 1, 2) { true } rescue [$!.class, $!.message]))
  p((a.send(m, nil, 2, 3) rescue [$!.class, $!.message]))
  p a.send(m) { |x| x < 3 }, a.send(m, -> { :none }) { |x| x > 5 }, a.send(m).class
end
