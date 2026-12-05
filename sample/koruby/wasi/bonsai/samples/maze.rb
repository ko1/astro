# 迷路を掘って、幅優先探索で解く: 掘る（再帰）と探す（キュー）で光る場所が入れ替わる
W, H = 19, 11
srand(7)
grid = Array.new(H * 2 + 1) { Array.new(W * 2 + 1, "#") }

def carve(grid, x, y)
  grid[y * 2 + 1][x * 2 + 1] = " "
  [[1, 0], [-1, 0], [0, 1], [0, -1]].shuffle.each do |dx, dy|
    nx, ny = x + dx, y + dy
    next if nx < 0 || ny < 0 || nx >= W || ny >= H
    next if grid[ny * 2 + 1][nx * 2 + 1] == " "
    grid[y * 2 + 1 + dy][x * 2 + 1 + dx] = " "
    carve(grid, nx, ny)
  end
end

def solve(grid, start, goal)
  prev = { start => nil }
  queue = [start]
  until queue.empty?
    cur = queue.shift
    break if cur == goal
    x, y = cur
    [[1, 0], [-1, 0], [0, 1], [0, -1]].each do |dx, dy|
      nxt = [x + dx, y + dy]
      next if grid[nxt[1]][nxt[0]] == "#" || prev.key?(nxt)
      prev[nxt] = cur
      queue << nxt
    end
  end
  path = []
  cur = goal
  while cur
    path << cur
    cur = prev[cur]
  end
  path
end

carve(grid, 0, 0)
start, goal = [1, 1], [W * 2 - 1, H * 2 - 1]
path = []
30.times { path = solve(grid, start, goal) }
path.each { |x, y| grid[y][x] = "." }
grid.each { |row| puts row.join }
puts "#{path.size} steps"
