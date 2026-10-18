# IO: an RS in another encoding than a UTF-32 stream's, readline limit rounded to a UTF-32 unit, readpartial keywords,
# foreach arity, fcntl(F_DUPFD) close-on-exec, registered encoding names in CRuby's spelling.
require 'fcntl'; require 'tmpdir'
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message.gsub(/\/tmp\S*/, 'TMP')}"; end
t(:foreach0) { IO.foreach }
t(:rp_kw_buf) { IO.pipe { |r, w| w.write "."; r.readpartial(1, +"", exception: false) } }
t(:rp_kw) { IO.pipe { |r, w| w.write "."; r.readpartial(1, exception: false) } }
f = File.open(__FILE__)
t(:cloexec_new) { g = IO.new(f.fcntl(Fcntl::F_DUPFD)); r = g.close_on_exec?; g.close; r }
t(:cloexec_dup) { g = f.dup; r = g.close_on_exec?; g.close; r }
Dir.mktmpdir { |d| File.open("#{d}/t", "w+b:utf-32le") { |fi| fi.write("0123456789"); fi.rewind; t(:lim4) { fi.readline(4).bytesize }; t(:lim3) { fi.readline(3).bytesize } } }
Dir.mktmpdir { |d| File.write("#{d}/u", "あいう\n"); File.open("#{d}/u") { |fi| t(:u8lim) { [fi.readline(2), fi.gets(1)] } } }
p "a".force_encoding("euc-jp").encoding.name, ("x".encode("utf-32le") + "y".encode("utf-32le")).encoding.to_s
