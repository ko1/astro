# File.read / IO.read / readlines / foreach with mode: "rb" or binmode: true and no encoding: BINARY (chunky_png reads its reference images so)
File.binwrite("rbm.dat", "a\xffb\r\nc")
[[{mode: "rb"}], [{mode: "rb:UTF-8"}], [{binmode: true}], [{mode: "r", binmode: true}], [{mode: "rb", encoding: "EUC-JP"}], [{}], [{mode: "rt"}], [{mode: "r:BINARY"}]].each do |(o)|
  s = File.read("rbm.dat", **o) rescue (p $!; next)
  p [o, s.encoding, s.bytesize]
end
p IO.read("rbm.dat", mode: "rb").encoding, File.readlines("rbm.dat", mode: "rb").map(&:encoding).uniq, File.foreach("rbm.dat", mode: "rb").first.encoding
p File.open("rbm.dat", mode: "rb", &:read).encoding, File.read("rbm.dat", 2, mode: "rb").encoding
File.delete("rbm.dat")   # leave the cwd as found
