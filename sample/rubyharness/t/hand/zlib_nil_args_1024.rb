# Zlib::Deflate.new / Inflate.new take nil for any argument as its default (CRuby's ARG_LEVEL / ARG_WBITS / ...);
# hexapdf passes its config's nil flate_memory.  koruby handed nil to deflateInit2 ("zstream init failed").
require "zlib"
p Zlib::Deflate.new(9, 15, nil).class, Zlib::Deflate.new(nil, nil, nil, nil).class, Zlib::Inflate.new(nil).class
d = Zlib::Deflate.new(nil, nil, nil)
p Zlib::Inflate.inflate(d.deflate("abc", Zlib::FINISH))
