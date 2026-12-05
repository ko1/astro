# ハノイの塔: 一番素直な再帰（同じ 3 行が深さを変えて光り続ける）
def hanoi(n, from, to, via, moves)
  return if n == 0
  hanoi(n - 1, from, via, to, moves)
  moves << [from, to]
  hanoi(n - 1, via, to, from, moves)
end

pegs = { a: (1..14).to_a.reverse, b: [], c: [] }
moves = []
hanoi(14, :a, :c, :b, moves)
moves.each { |f, t| pegs[t].push(pegs[f].pop) }
puts "#{moves.size} moves"
p moves.first(5)
p pegs.transform_values(&:size)
