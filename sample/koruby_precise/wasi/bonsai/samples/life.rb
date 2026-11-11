# ライフゲーム: グライダーが盤面を斜めに進む
W, H = 24, 12

def step(cells)
  Array.new(H) do |y|
    Array.new(W) do |x|
      n = 0
      (-1..1).each do |dy|
        (-1..1).each do |dx|
          next if dx == 0 && dy == 0
          n += 1 if cells[(y + dy) % H][(x + dx) % W]
        end
      end
      cells[y][x] ? (n == 2 || n == 3) : n == 3
    end
  end
end

cells = Array.new(H) { Array.new(W, false) }
[[1, 0], [2, 1], [0, 2], [1, 2], [2, 2]].each { |x, y| cells[y][x] = true }
[[10, 5], [11, 5], [12, 5]].each { |x, y| cells[y][x] = true }   # blinker

40.times { cells = step(cells) }
cells.each { |row| puts row.map { |c| c ? "#" : "." }.join }
