# テキストモード（"rt" の universal newline）で先読みした後の binmode: まだ読んでいない分は元のバイト列（"\r\n"）で返す（CRuby、test_io_m17n の test_binmode）（11/24）
f0 = File.expand_path("bm_fixture/crlf_1124.txt", __dir__)
open(f0, "rt") { |f| p f.getc, f.getc; f.binmode; p f.getc, f.getc, f.read }
open(f0, "rt") { |f| p f.gets; f.binmode; p f.read }
open(f0, "r") { |f| p f.getc; f.binmode; p f.read }
open(f0, "rt") { |f| p f.read(1); f.binmode; p f.read(3), f.binmode? }
open(f0, "rt") { |f| p f.read }
