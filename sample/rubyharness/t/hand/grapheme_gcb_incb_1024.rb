# Grapheme clusters: GB9c (InCB conjuncts) and Onigmo's exact Grapheme_Cluster_Break values (Thai SARA AM is a SpacingMark)
# over random sequences of members of every GCB / InCB / ExtPict class (2026-10-24).
POOL = %w[1f3fd 1d1ac 1d16f 2de7 1b42 1da31 16f76 a8bc 1ba7 1938 1c2a 1084 1f1ed 1f1f5 1f1f9 1f1ff 1f1e8 1f1e9 e0e07 e034c e0426 e0f13 e0c35 e0339 601 d4e 11f02 890 111c2 602 a97b 114f 1130 1125 1114 a962 1191 1175 d7b8 117d 1199 1160 11ba d7e8 11ca d7e6 11a9 d7cb b8cc d520 c5d0 d5e4 b6d4 c42c c6f6 bb2b c0b1 d69b cc77 b50a 200d d a 11f04 d2a b25 1b15 1a52 aa69 9cd 11a99 b4d 1039 10a3f a9c0 1a5b 1e4ed 2df5 64c 1344b dca 1f311 1f205 1f397 1fc19 1f238 1fe00 1f3fb 1f3fc 1f3fe 1f3ff 61 20 41 3042].map { _1.to_i(16) }
r = Random.new(7)
p ["त्र", "क्‍ष", "त्र्य", "aำ", "क୍त"].map { _1.grapheme_clusters.size }
2000.times do |i|
  s = Array.new(r.rand(1..10)) { POOL[r.rand(POOL.size)] }.pack("U*")
  a = s.grapheme_clusters.map(&:size)
  b = s.scan(/\X/).map(&:size)
  puts "#{i}: #{a.inspect}#{a == b ? "" : " X#{b.inspect}"}"
end
