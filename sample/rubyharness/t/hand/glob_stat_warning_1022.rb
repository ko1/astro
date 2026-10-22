# Dir.glob of a looked-up path under an unreadable directory warns ($VERBOSE) do_lstat / do_stat (a trailing `/`),
# as CRuby's sys_warning; a missing path stays silent.
require 'tmpdir'
require 'stringio'
Dir.mktmpdir do |d|
  Dir.chdir(d) do
    Dir.mkdir("d1"); File.write("d1/x", ""); Dir.mkdir("d2"); Dir.mkdir("d2/x")
    File.chmod(0, "d1"); File.chmod(0, "d2")
    begin
      next puts("readable") if File.readable?("d1")   # root
      $VERBOSE = true
      [["d1/x"], ["d2/x/"], ["d1/*"], ["nope/x"]].each do |pat,|
        $stderr = StringIO.new
        r = Dir.glob(pat)
        w = $stderr.string
        $stderr = STDERR
        p [pat, r, w.sub(/\A.*?warning: /, "warning: ")]
      end
    ensure
      $VERBOSE = false
      File.chmod(0700, "d1"); File.chmod(0700, "d2")
    end
  end
end
