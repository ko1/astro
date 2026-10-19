# File.expand_path keeps a leading "//" root until a ".." pops past it; ~user as the base; ~ is in the fs encoding;
# basename / join reject ASCII-incompatible parts; a basename suffix never cuts a character
def t(label)
  r = yield
  p [label, r]
rescue Exception => ex
  p [label, ex.class, ex.message]
end
[["//"], ["//."], ["//.."], [".", "//"], ["//foo", "//bar"], ["/foo", "//bar"], ["../x", "//"], ["../x", "/"], ["..", "/"],
 ["///a"], ["////a/b/.."], ["x", "///y"], [".", "///"], ["../..", "//a/b"], ["//a/../b"], ["//a/.."], ["/a/b/../c/./d/"]].each do |a|
  t(a) { File.expand_path(*a) }
end
t(:unknown_user_base) { File.expand_path(".", "~foo_bar_baz_unknown_user_wahaha") }
t(:tilde_enc) { File.expand_path("~".encode("US-ASCII")).encoding }
t(:join16) { File.join("a".encode("UTF-16LE"), "b".encode("UTF-16LE")) }
t(:basename16) { File.basename("foo.ext", ".*".encode("utf-16le")) }
t(:basename_nul) { File.basename("", "\0") }
t(:basename_cp932) { s = "foo\x93_a".force_encoding("cp932"); File.basename(s, "_a") == s }
t(:basename_plain) { File.basename("x.rb", ".rb") }
# Enumerator::Generator#each: keywords stay keywords; no block is fine until something is yielded
g = Enumerator::Generator
t(:gen_noblock) { g.new { |_| :ran }.each(**{}) }
t(:gen_kw) { g.new { |_, **x| x }.each(a: 1) }
t(:gen_poshash) { g.new(&->(_, **x) { x }).each({a: 1}) }
t(:gen_yield_noblock) { g.new { |y| y << 1 }.each }
