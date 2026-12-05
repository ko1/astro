# 編集距離（動的計画法）: 二重ループで表を埋めて、最後に辿り直す
def distance(a, b)
  d = Array.new(a.size + 1) { |i| Array.new(b.size + 1) { |j| i == 0 ? j : (j == 0 ? i : 0) } }
  (1..a.size).each do |i|
    (1..b.size).each do |j|
      cost = a[i - 1] == b[j - 1] ? 0 : 1
      d[i][j] = [d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + cost].min
    end
  end
  d
end

def script(a, b, d)
  i, j, ops = a.size, b.size, []
  while i > 0 || j > 0
    if i > 0 && j > 0 && a[i - 1] == b[j - 1] && d[i][j] == d[i - 1][j - 1]
      ops.unshift("=#{a[i - 1]}"); i -= 1; j -= 1
    elsif i > 0 && j > 0 && d[i][j] == d[i - 1][j - 1] + 1
      ops.unshift("~#{b[j - 1]}"); i -= 1; j -= 1
    elsif i > 0 && d[i][j] == d[i - 1][j] + 1
      ops.unshift("-#{a[i - 1]}"); i -= 1
    else
      ops.unshift("+#{b[j - 1]}"); j -= 1
    end
  end
  ops
end

WORDS = %w[kitten sitting saturday sunday abstract syntax tree interpreter partial evaluation]
WORDS.each_cons(2) do |a, b|
  d = nil
  20.times { d = distance(a, b) }
  puts "#{a} -> #{b}: #{d[a.size][b.size]}  #{script(a, b, d).join(" ")}"
end
