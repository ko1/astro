# マンデルブロ集合を文字で描く: 浮動小数の二重ループ
def escape(cr, ci, limit)
  zr = zi = 0.0
  limit.times do |i|
    zr, zi = zr * zr - zi * zi + cr, 2.0 * zr * zi + ci
    return i if zr * zr + zi * zi > 4.0
  end
  limit
end

CHARS = " .:-=+*#%@"
(-12..12).each do |y|
  line = +""
  (-39..20).each do |x|
    n = escape(x / 20.0, y / 10.0, 60)
    line << CHARS[[n, CHARS.size - 1].min]
  end
  puts line
end
