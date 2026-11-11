# 二分木を作って数える: 生成（再帰）と走査（再帰）が交互に光る
Node = Struct.new(:left, :right)

def make(depth)
  depth == 0 ? Node.new(nil, nil) : Node.new(make(depth - 1), make(depth - 1))
end

def check(node)
  node.left ? 1 + check(node.left) + check(node.right) : 1
end

max = 12
long_lived = make(max)
4.step(max, 2) do |d|
  iters = 1 << (max - d + 2)
  total = 0
  iters.times { total += check(make(d)) }
  puts "#{iters} trees of depth #{d}: #{total}"
end
puts "long lived tree of depth #{max}: #{check(long_lived)}"
