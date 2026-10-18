# IO: ungetc past the fixed buffer, a write after a read-ahead (io_unread), dup keeps #timeout, reopen (the receiver's
# read-ahead, binmode, a new mode's encodings, encoding:), IO.pipe(enc, binmode:), close of a closed fd (EBADF),
# copy_stream (Pathname, Tempfile, src_offset on a non-IO, ASCII-8BIT chunks), $stdout = STDERR, advise Float, NOFOLLOW.
require 'tmpdir'; require 'pathname'; require 'tempfile'; require 'stringio'
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message.gsub(/\/tmp\S*/, 'TMP')}"; end
t(:ungetc_big) { IO.pipe { |r, w| w.close; 200.times { r.ungetc "a" * 1000 } } }
t(:ungetc_ok) { IO.pipe { |r, w| w << "xy"; w.close; r.ungetc "a" * 9000; r.read.size } }
Dir.mktmpdir do |d|
  Dir.chdir(d) do
    t(:unread) { File.open("f", "w+b") { |f| f.write "abcd\n"; f.rewind; f.read(3); f.ungetc "c"; f.write "xyz" }; File.read("f") }
    t(:unread_copy) { File.open("f", "w+b") { |f| f.write "abcd\n"; f.rewind; f.read(3); f.ungetc "c"; IO.pipe { |r, w| w << "xyz"; w.close; IO.copy_stream(r, f) } }; File.read("f") }
    File.write("a.txt", "foo\nbar\nbaz\n")
    t(:reopen_twice) { File.open("f") { |f| f2 = File.open("a.txt"); f.reopen(f2); r = [f.gets, f.gets]; f.reopen(f2); r << f.gets; f2.close; r } }
    t(:reopen_bin) { f1 = File.open("a.txt"); f2 = File.open("a.txt"); f1.binmode; f1.reopen(f2); r = f1.binmode?; f1.close; f2.close; r }
    File.write("e.txt", "紅玉bar\n")
    t(:reopen_mode_enc) { File.open("a.txt") { |f| f.gets; f.reopen("e.txt", "r:UTF-8:EUC-JP"); s = f.gets; [s.encoding, s.b] } }
    t(:reopen_opt_enc) { File.open("a.txt") { |f| f.reopen("e.txt", encoding: "ASCII-8BIT"); s = f.gets; [s.encoding, s] } }
    t(:copy_pathname) { File.write("src", "ok"); IO.copy_stream(Pathname.new("src"), Pathname.new("dst")); File.read("dst") }
    t(:copy_tempfile) { dst = Tempfile.new("x"); n = IO.copy_stream(StringIO.new("abcd"), dst); r = [n, dst.pos]; dst.close!; r }
    t(:copy_strio_off) { IO.pipe { |r, w| IO.copy_stream(StringIO.new("abcd"), w, 3, 1) } }
    t(:copy_chunk_enc) { File.write("b", "x" * 10); o = Object.new; def o.write(s) = (@e = s.encoding; s.bytesize); def o.e = @e; IO.copy_stream("b", o); o.e }
    t(:advise_f) { File.open("a.txt") { |f| [f.advise(:normal, 0, 1.5), (f.advise(:normal, 0, 9999e99) rescue $!.class)] } }
    t(:nofollow) { File.symlink("a.txt", "sl"); File.foreach("sl", open_args: [File::RDONLY | File::NOFOLLOW]) {} }
  end
end
t(:pipe_enc_bin) { IO.pipe("UTF-8:UTF-8", binmode: true) { |r, w| [w.binmode?, w.external_encoding, r.binmode?] } }
t(:pipe_bin) { IO.pipe(binmode: true) { |r, w| [w.binmode?, w.external_encoding, r.external_encoding] } }
t(:dup_timeout) { IO.pipe { |r, w| r.timeout = 0.25; r.dup.timeout } }
t(:close_ebadf) { f = File.open(__FILE__); IO.for_fd(f.fileno).close; f.close }
t(:pipe_ebadf) { IO.pipe { |r, w| IO.open(w.fileno) {} } }
t(:pipe_autoclose) { IO.pipe { |r, w| r.autoclose = false; IO.new(r.fileno).close; :ok } }
t(:stdout_stderr) { IO.popen([RbConfig.ruby, "-e", "$stdout = STDERR; puts 'to err'", err: [:child, :out]]) { |io| io.read } }
t(:para_utf32) { IO.pipe { |r, w| r.binmode; w.binmode; r.set_encoding(Encoding::US_ASCII, Encoding::UTF_32BE); w.print("ab\n\n\ncd\n"); w.close; [r.gets(""), r.gets] } }
