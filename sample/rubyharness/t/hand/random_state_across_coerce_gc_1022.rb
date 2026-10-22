# Random#rand with an argument that needs #to_int (or a negative Bignum): the conversion can collect, and the
# generator state lives in a movable String, so the draw must re-find it (koruby drew from / advanced the
# state's old copy: under GC STRESS the sequence repeated instead of following CRuby's).
lim = Object.new
def lim.to_int = (Array.new(50) { |i| "s#{i}" }; 1000)
r = Random.new(42)
p 20.times.map { r.rand(lim) }
r2 = Random.new(7)
srand(9)
p 10.times.map { rand(-(2**70)) % 1000 }
p 10.times.map { Random.new(3).then { |g| [g.rand(lim), g.rand(lim)] } }
srand(5)
p 10.times.map { rand(lim) }
