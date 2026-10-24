# A stream opened writable with no encoding of its own (r+ / w+ / a+ / Integer modes, Tempfile) reads in the default
# external as it is when reading (CRuby's io_read_encoding): msgpack's spec sets it to BINARY and reads a Tempfile back
require "tempfile"
P = File.join(Dir.tmpdir, "korb_rw_enc_#{$$}.txt")
File.write(P, "q\xff".b)
Encoding.default_external = "ASCII-8BIT"
[["r+"], ["w+"], ["a+"], [File::RDWR]].each do |m|
  File.open(P, *m) { |f| f.write("q\xff".b) if m == ["w+"]; f.rewind; p [m, f.external_encoding, f.read.encoding] }
end
Tempfile.open("x") { |f| f.write("z".b); f.rewind; p f.read.encoding }
Encoding.default_external = "UTF-8"
File.open(P, "r+") { |f| p f.read.encoding }
p File.open(P, "r") { |f| f.read.encoding }
File.delete(P)
