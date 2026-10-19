# Marshal: 'C' relabelling a struct of another size, Time without _dump, symbol encodings, bad links
W = Struct.new(:a, :b, :c, :d, :e); N = Struct.new(:a)
wide = Marshal.dump(W.new(1, 2, 3, 4, 5)).byteslice(2..)
narrow = Marshal.dump(N.new(6)).byteslice(2..)
p((Marshal.load("\x04\b[\b".b + wide + narrow + "C;\0@\a".b) rescue $!))
class T2 < Time; undef _dump; end
p((Marshal.dump(T2.at(0)) rescue $!))
class Unl < Time; alias _dump_data _dump; undef _dump; end
d = Marshal.dump(Unl.at(0))
p d[0, 8], (Marshal.load(d) rescue $!)
data = Marshal.dump(:K).sub(/:\x06K/, "I\\&\x06:\x0dencoding\"\x0dUTF-16LE")
p((Marshal.load(data) rescue $!))
p((Marshal.load("\x04\b[\x06@\x09") rescue $!))
p Marshal.load(Marshal.dump([:a, :a, "x", Time.at(0).utc]))
