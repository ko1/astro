# Dir.open's error and Dir#inspect in the path's encoding; a glob segment without magic is looked up (a 0300
# directory still leads on, but not behind a **), and an unreadable directory warns under $VERBOSE
require "tmpdir"
require "stringio"
Dir.mktmpdir do |d|
  Dir.chdir(d) do
    paths = ["\u{3042}".encode("sjis"), "\u{ff}".encode("iso-8859-1")]
    p paths.map { |path| (Dir.open(path) rescue [$!.class, $!.message.encoding, $!.message.b]) }
    p paths.map { |path| (Dir.new(path) rescue [$!.class, $!.message.encoding]) }
    paths.each { |path| Dir.mkdir(path) }
    p paths.map { |path| Dir.open(path) { |x| [x.inspect.encoding, x.path.encoding] } }
    p Dir.open(".") { |x| x.inspect.encoding }
  end
end
require "tmpdir"
Dir.mktmpdir do |d|
  Dir.chdir(d) do
    Dir.mkdir("ab"); File.write("ab/x", ""); Dir.mkdir("cd"); File.write("cd/y", ""); File.write(".h", "")
    File.chmod(0300, "ab")
    begin
      p Dir.glob("ab/*"), Dir.glob("a*/x"), Dir.glob("**/x"), Dir.glob("ab/x"), Dir.glob("./ab"), Dir.glob("ab/"),
        Dir.glob("AB/x"), Dir.glob("ab/x", File::FNM_CASEFOLD), Dir.glob("**/ab/x"), Dir.glob("*/y"), Dir.glob(".h"),
        Dir.glob("cd/y"), Dir.glob("{ab,cd}/{x,y}"), Dir.glob("cd/../ab/x"), Dir.glob("cd/./y"), Dir.glob("c\\d/y")
      $VERBOSE = true
      o = $stderr; $stderr = StringIO.new
      begin; Dir.glob("ab/*"); w = $stderr.string; ensure; $stderr = o; end
      $VERBOSE = false
      p w[/warning: .*/]
    ensure
      File.chmod(0700, "ab")
    end
  end
end
