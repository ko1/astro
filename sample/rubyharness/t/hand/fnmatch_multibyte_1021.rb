# File.fnmatch steps whole characters of the pattern's encoding ([a-あ], ?, *, literals); an O_TMPFILE File has no path.
p File.fnmatch("[a-あ]*", "あ"), File.fnmatch("[a-あ]*", "ぃ"), File.fnmatch("[あ-う]", "い"), File.fnmatch("?", "あ"), File.fnmatch("[!あ]", "い")
p File.fnmatch("*あ", "いいあ"), File.fnmatch("a?c", "aあc"), File.fnmatch("\\あ", "あ"), File.fnmatch("[\\]]", "]"), File.fnmatch("[a-c]", "B", File::FNM_CASEFOLD)
p File.fnmatch("**/*.rb", "a/b/c.rb", File::FNM_PATHNAME), File.fnmatch("{a,b}*", "bx", File::FNM_EXTGLOB), File.fnmatch("*", ".x"), File.fnmatch("[", "[")
e = "[a-あ]*".encode("EUC-JP"); p File.fnmatch(e, "あ".encode("EUC-JP")), File.fnmatch("?".encode("EUC-JP"), "あ".encode("EUC-JP"))
require "tmpdir"
Dir.mktmpdir { |d| io = File.open(d, File::RDWR | File::TMPFILE); io.write "foo"; io.flush; p io.size, io.path; io.close }
File.open(__FILE__) { |f| p f.path == __FILE__ }
