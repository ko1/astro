# Warning.warn に渡る文字列の全体（file:line: の位置つき）と kwargs。Regexp.new の 3 引数は ArgumentError（監査 124、11/25）
require "tmpdir"
require "fileutils"
$VERBOSE = true
dir = Dir.mktmpdir
module Warning
  def self.warn(m, **kw) = raise(RuntimeError, m.inspect.gsub(Dir.tmpdir, "TMP").gsub(/d\d+-\d+-\w+/, "DIR") + " " + kw.inspect)
end
def t(l) = (begin; r = yield; p(r); rescue Exception => e; p [l, e.class, e.message]; end)
path = File.join(dir, "f.txt"); File.write(path, "abc")
t(:struct_twice) { Struct.new("WarnLocY"); Struct.new("WarnLocY"); :ok }
t(:bom_mode) { File.open(path, "rb:BOM|ascii") { _1.class } }
t(:bom_opt) { File.open(path, "r", encoding: "BOM|ascii") { _1.class } }
t(:bom_read) { File.read(path, mode: "r:BOM|ascii") }
t(:bom_unsupported) { File.open(path, "r:BOM|zz-no-such") { _1.class } }
t(:format_extra) { format("%d", 1, 2) }
FileUtils.rm_rf(dir)
