# 長さ 0 の IO#pread / #sysread は渡した buffer を空にして返す（4.1、encoding は buffer のまま、凍っていれば FrozenError）。IO#read(len) の #to_int が Integer 以外を返したら「can't convert X into Integer (X#to_int gives Y)」（11/24）
File.open(__FILE__) do |f|
  b = +"foo"; p f.pread(0, 4, b).equal?(b), b
  b = +"existing"; p f.sysread(0, b).equal?(b), b
  b = "abc".encode("UTF-16LE"); f.sysread(0, b); p b.encoding, b.bytesize
  p((f.sysread(0, "x".freeze) rescue $!.class), (f.pread(0, 0, "y".freeze) rescue $!.class))
  p f.pread(0, 400), f.sysread(0)
  o = Object.new; def o.to_int = "no"
  p((f.read(o) rescue [$!.class, $!.message]))
  p((f.read(Object.new) rescue [$!.class, $!.message]))
  n = Object.new; def n.to_int = 3
  p f.read(n)
end
