# The message of an Errno raised for a path that could not be opened is in the path's encoding when that is
# non-ASCII and ASCII-compatible (CRuby's rb_syserr_fail_path): it was BINARY.
require "tmpdir"
Dir.mktmpdir("koerr") do |d|
  Dir.chdir(d) do
    paths = ["\u{3042}".encode("sjis"), "\u{ff}".encode("iso-8859-1"), "\u{3042}", "abc"]
    p paths.map { |path| (open(path) rescue $!.message.encoding) }
    p paths.map { |path| (File.open(path, "r") rescue [$!.class, $!.message.encoding]) }
    p((File.read("\u{3042}".encode("euc-jp")) rescue [$!.class, $!.message.encoding]))
    p((File.readlines("\u{ff}".encode("iso-8859-1")) rescue [$!.class, $!.message.encoding]))
  end
end
