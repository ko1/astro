# Random (dup / seed / Marshal / fork) and big-number text conversions (2026-10-17)
def chk(m, init = 0)
  srand(init)
  rnds = [Random.new(init)]; rnds2 = [rnds[0].dup]; rnds3 = [rnds[0].dup]
  out = []
  5.times do |i|
    w = rand(m)
    out << [w, rnds.map { _1.rand(m) }, rnds2.map { _1.rand(i...(m+i)) - i }, rnds3.map { _1.rand(i..(m+i-1)) - i }]
    rnds << Marshal.load(Marshal.dump(rnds[-1]))
    rnds2 << Marshal.load(Marshal.dump(rnds2[-1]))
  end
  p out
end
chk(0x3fffffff); chk(0x100000000)
r = Random.new(0); r.rand; d = r.dup; p r.rand(100), d.rand(100)
m = Marshal.load(Marshal.dump(r)); p m.rand(100), r.rand(100), m.seed == r.seed
seed = Random.seed; r1 = Random.rand; p r1 == Random.new(seed).rand; srand seed; p rand == r1
p Random.seed.bit_length > 64, Random.new.seed.bit_length > 64, Random.new_seed.bit_length > 64, srand.bit_length > 64
srand(0); r = Random.new(0); x = r.bytes(1); p x == Random.bytes(1), Random.bytes(3) == r.bytes(3)
srand(5); p srand(7), Random.seed
r = Random.new(3); d = r.dup; p r.rand == d.rand, r == d
r = IO.popen("-") { |io| io ? io.read : (print Random.rand; exit!) }
p r != Random.rand.to_s
srand(1); a = fork { r1 = Random.new(1); exit!(Array.new(4) { rand(1000) } == Array.new(4) { r1.rand(1000) } ? 1 : 0) }; Process.wait(a); p $?.exitstatus   # 4 draws: a chance match is 1e-12
def (gen = Object.new).rand(*) = -1
p(([1,2,3].sample(random: gen) rescue $!))
def (gen2 = Object.new).rand(*) = 100
p(([1,2,3].sample(random: gen2) rescue $!))
p((Random.new.__send__(:marshal_load, 0) rescue $!.class))
p((Marshal.load("\x04\bU:\vRandom" + Marshal.dump([1,0,1])[2..]) rescue $!))
p((Marshal.load("\x04\bU:\vRandom" + Marshal.dump([1,2,3,4])[2..]) rescue $!))
r = Random.new(0).freeze; p((r.__send__(:initialize, r) rescue $!.class))
p((Random.new(1).rand(1..) rescue $!.class), (Random.new(1).rand(..1) rescue $!.class))
r = Random.new(7); 3.times { r.rand }; m = Marshal.load(Marshal.dump(r)); p m.rand == r.rand, m == r
p Marshal.load("\x04\bU:\vRandom" + Marshal.dump([123456789])[2..]).seed
p "123456789012345678901234567890".to_i, "-0x1234567890abcdef1234_5678".to_i(16), "1234567890123456789012__34".to_i, "12345678901234567890_".to_i, "12345678901234567890_1_2x9".to_i, "ffffffffffffffffffffzz".to_i(16), "0b" + "1"*100, ("0b" + "1"*100).to_i(0), ("1"*70).to_i(2), ("Z"*30).to_i(36), "99999999999999999999".to_i(8)
p (("9"*50000).to_i % 1000003), "123_456_789_012_345_678_901".to_i
p Integer("123456789012345678901234567890"), Integer("-0x1234567890abcdef1234_5678"), (Integer("1234567890123456789012__34") rescue $!), (Integer("12345678901234567890_") rescue $!), Integer("0b"+"1"*100), Integer("0o"+"7"*40), Integer("9"*30, 16)
p "0x" + "f"*30, ("f"*30).hex, ("-" + "7"*40).oct, ("0b"+"1"*80).oct, ("f"*30 + "_f").hex, ("f"*30 + "__f").hex, ("1"*30 + "z").hex
p "123456789012345678901234567890.123456789012345678901_2e5".to_r, "1_000_000_000_000_000_000_000/3_000".to_r, "-12345678901234567890.5".to_r, "0.000000000000000000001234".to_r
p (Integer("9"*50000) % 1000003), ("9"*50000).to_r.to_i % 1000003, ("f"*50000).hex % 1000003
s = "9"*3000; p s.to_c == Complex(s.to_i, 0), ("1"*40+"+"+"2"*40+"i").to_c
p ("9"*30).to_c, ("9"*19).to_c, ("9"*18).to_c, "123456789012345678901234567890".to_c, "1e30".to_c, ("9"*30 + "i").to_c
[100, 300, 308, 309, 310, 400].each { |n| s = "9"*n; c = s.to_c; p [n, c.real.class, c.real == s.to_i] }
[500, 511, 512, 513, 1000].each { |n| s = "9"*n; c = s.to_c; p [n, c.real.class, c.real == s.to_i, c.real.to_s.size] }
xs = [0, 5, 2**64, 2**64-1, 10**30, 10**40+7, 3**200, 2**1000+1, 2**4096-1, 16**100]
[2, 3, 7, 10, 16, 36, 100, 256, 1000, 2**32, 2**31, 2**40-1, 2**33].each { |b| xs.each { |x| d = x.digits(b); print d.each_with_index.sum { |v, i| v * (i + 7) } % 1000003, " ", d.size, " " } }
puts
p (2**100).digits(2**64), (2**100).digits(2**65), (10**25).digits(10**20), 0.digits(2**70), (3**100).digits(2**64+1)
p(((-(2**70)).digits(2**64) rescue $!), ((2**70).digits(-(2**64)) rescue $!))
xs = [0, 1, 127, 128, 2**56, 2**57-1, 2**57, 2**63, 2**64, 2**64-1, 2**100+3, 3**300, 2**700-1, 2**7000]
xs.each { |x| w = [x].pack("w"); r = [x].pack("R"); s = [x].pack("r"); n = [-x].pack("r"); p [w.bytesize, w.sum, w.unpack1("w") == x, r.bytesize, r.sum, r.unpack1("R") == x, s.sum, s.unpack1("r") == x, n.bytesize, n.sum, n.unpack1("r") == -x] }
p [-64, -65, 63, 64, -2**70, 2**70-1, -2**69].map { |x| [x].pack("r").unpack("C*") }
p "\x81\x80\x80\x80\x80\x80\x80\x80\x80\x80\x00\x05".unpack("w*"), "\x81".unpack("w"), "\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\x7f".unpack("w")
p "\x81".unpack("w"), "\x05\x81".unpack("w*"), "\x05\x81".unpack("w2"), "\x81\x80".unpack1("w"), ("\xff"*20).unpack("w")
[2**64, -(2**64), 2**64-1, 2**80+5, -(2**100)+1, 2**1000, 2**31, 2**62, -(2**62)-1, 2**65536-1].each { |n| d = Marshal.dump(n); p [d.bytesize, d.unpack1("H*")[0,40], Marshal.load(d) == n] }
