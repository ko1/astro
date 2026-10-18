# IO small edges: negative offset, uninitialized/reinitialized streams, pipe binmode, Fcntl lock constants, RS encoding mismatch.
require 'tmpdir'
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message.sub(Dir.tmpdir, "TMP").sub(/d2026\S*\//, "D/")}"; end
require 'tmpdir'; require 'fcntl'
dir = Dir.mktmpdir; f = File.join(dir, "x"); File.write(f, "abc")
t(:write_neg) { IO.write(f, "x", -1) }
t(:binwrite_neg) { IO.binwrite(f, "x", -1) }
t(:ungetc_w) { File.open(f, "w") { |w| w.ungetc("a") } }
t(:close_uninit) { IO.allocate.close }
t(:readpartial_neg) { r, w = IO.pipe; r.readpartial(-1) }
t(:pipe_binmode) { r, w = IO.pipe(binmode: true); [r.binmode?, w.binmode?] }
t(:cloexec) { r, w = IO.pipe; [r.close_on_exec?, File.open(f).close_on_exec?] }
t(:fcntl_wrlck) { [Fcntl.const_defined?(:F_WRLCK), Fcntl.const_defined?(:F_SETLKW)] }
t(:foreach_limit0) { IO.foreach(f, 0) {} }
t(:readline_rs) { File.open(f) { |io| io.readline("あ".encode("UTF-16LE")) } }
t(:advise_noarg) { File.open(f) { |io| io.advise } }
t(:reinit) { File.open(f) { |io| io.send(:initialize) } }
