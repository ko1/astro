# 数独を解く: 候補を絞ってバックトラック
PUZZLE = <<~P
  53..7....
  6..195...
  .98....6.
  8...6...3
  4..8.3..1
  7...2...6
  .6....28.
  ...419..5
  ....8..79
P

def candidates(g, r, c)
  used = {}
  9.times do |k|
    used[g[r][k]] = true
    used[g[k][c]] = true
  end
  br, bc = r / 3 * 3, c / 3 * 3
  3.times { |i| 3.times { |j| used[g[br + i][bc + j]] = true } }
  (1..9).reject { |v| used[v] }
end

def solve(g)
  best = nil
  9.times do |r|
    9.times do |c|
      next if g[r][c] != 0
      cs = candidates(g, r, c)
      return false if cs.empty?
      best = [r, c, cs] if best.nil? || cs.size < best[2].size
    end
  end
  return true unless best
  r, c, cs = best
  cs.each do |v|
    g[r][c] = v
    return true if solve(g)
  end
  g[r][c] = 0
  false
end

grid = PUZZLE.lines.map { |l| l.chomp.chars.map { |ch| ch == "." ? 0 : ch.to_i } }
solve(grid)
grid.each { |row| puts row.join(" ") }
