# Warning.warn が raise したとき、C から出す警告の呼び出し元に例外が届く（11/25）
require "tmpdir"
require "fileutils"
class WarnBoom < StandardError; end
module Warning
  @log = []
  class << self; attr_reader :log; end
  def self.warn(msg, category: nil)
    @log << msg.sub(/\A(?:\S+:\d+: )?warning: /, "")
    raise WarnBoom, "boom: #{msg.sub(/\A(?:\S+:\d+: )?warning: /, "").sub(/\A\/\S*noperm/, "DIR\/noperm")}" if @raise
    super
  end
  def self.raise_on(v) = @raise = v
end
def t(l)
  Warning.raise_on(true)
  r = yield
  Warning.raise_on(false)
  p [l, :ok, r.class]
rescue Exception => e
  Warning.raise_on(false)
  p [l, e.class, e.message]
end
dir = Dir.mktmpdir
path = File.join(dir, "f.txt"); File.write(path, "abc")
t(:bom_non_utf) { File.open(path, "r:BOM|ISO-8859-1") { |f| f.read } }
t(:bom_unsupported) { File.open(path, "r:BOM|zz-no-such-enc") { |f| f.read } }
t(:bom_opt) { File.open(path, "r", encoding: "BOM|ISO-8859-1") { |f| f.read } }
t(:bom_utf_ok) { File.open(path, "r:BOM|UTF-8") { |f| f.read } }
sub = File.join(dir, "noperm"); Dir.mkdir(sub); File.write(File.join(sub, "x"), "1"); File.chmod(0, sub)
$VERBOSE = true
t(:glob_eacces) { Dir.glob(File.join(dir, "noperm", "*")) }
$VERBOSE = false
File.chmod(0700, sub)
t(:re_historical) { /a/n.match("あ") }
t(:re_n_ok) { /a/n.match("abc") }
t(:remove_init) { Class.new { def initialize; end; remove_method :initialize } }
t(:struct_twice) { Struct.new("WarnBoomX"); Struct.new("WarnBoomX") }
$VERBOSE = true
t(:format_extra) { format("a", 1) }
$VERBOSE = false
p Warning.log.size > 0
p Struct::WarnBoomX.class
FileUtils.rm_rf(dir) rescue nil
