# N クイーン: 置けるところに置いて、だめなら戻る（バックトラック）
def solve(n, row, cols, d1, d2)
  return 1 if row == n
  count = 0
  n.times do |c|
    next if cols[c] || d1[row + c] || d2[row - c + n]
    cols[c] = d1[row + c] = d2[row - c + n] = true
    count += solve(n, row + 1, cols, d1, d2)
    cols[c] = d1[row + c] = d2[row - c + n] = false
  end
  count
end

(4..8).each do |n|
  puts "#{n} queens: #{solve(n, 0, [], [], [])}"
end
