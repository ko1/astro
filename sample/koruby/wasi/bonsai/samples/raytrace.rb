# 文字のレイトレーサ: Vec クラスの演算子メソッドが光る
class Vec
  attr_reader :x, :y, :z

  def initialize(x, y, z)
    @x, @y, @z = x, y, z
  end

  def +(o) = Vec.new(@x + o.x, @y + o.y, @z + o.z)
  def -(o) = Vec.new(@x - o.x, @y - o.y, @z - o.z)
  def *(k) = Vec.new(@x * k, @y * k, @z * k)
  def dot(o) = @x * o.x + @y * o.y + @z * o.z
  def norm = self * (1.0 / Math.sqrt(dot(self)))
end

Sphere = Struct.new(:center, :radius)

def hit(sphere, orig, dir)
  oc = orig - sphere.center
  b = oc.dot(dir)
  c = oc.dot(oc) - sphere.radius * sphere.radius
  d = b * b - c
  return nil if d < 0
  t = -b - Math.sqrt(d)
  t > 0 ? t : nil
end

SCENE = [Sphere.new(Vec.new(0.0, -0.3, 3.0), 1.0), Sphere.new(Vec.new(1.6, 0.6, 4.0), 0.7)]
LIGHT = Vec.new(-1.0, 1.0, -1.0).norm
SHADES = ".:-=+*#%@"
EYE = Vec.new(0.0, 0.0, 0.0)

(-5..8).each do |j|
  line = +""
  (-30..30).each do |i|
    dir = Vec.new(i / 30.0, -j / 11.0 * 0.75, 1.0).norm
    best = nil
    SCENE.each do |s|
      t = hit(s, EYE, dir)
      best = [t, s] if t && (best.nil? || t < best[0])
    end
    if best
      n = (dir * best[0] - best[1].center).norm
      l = [n.dot(LIGHT), 0.0].max
      line << SHADES[(l * (SHADES.size - 1)).round]
    else
      line << " "
    end
  end
  puts line.rstrip
end
