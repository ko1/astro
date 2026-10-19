# eval of an ASCII-incompatible source; nil.instance_eval { def } lands on NilClass; Dir.glob's ** order
p((eval("1".encode("utf-16le")) rescue $!), (Object.new.instance_eval("1".encode("utf-16le")) rescue $!),
  (Class.new.class_eval("1".encode("utf-16le")) rescue $!), (binding.eval("1".encode("utf-32be")) rescue $!), eval("1+1".encode("euc-jp")))
[Object.new, [], nil, true, false].each do |o|
  o.instance_eval { def defd_ie() :ok end }
  p [o.class, o.defd_ie]
  class << o; remove_method :defd_ie; end
end
nil.instance_exec { def ww_nil; :w; end }
p NilClass.instance_methods(false).include?(:ww_nil), nil.ww_nil
require "tmpdir"; require "fileutils"
Dir.mktmpdir do |root|
  %w[a a-b a/x a/x/y b c.d .h .h/z].each { |d| FileUtils.mkdir_p(File.join(root, d)) }
  %w[a/f.c a-b/g.c a/x/y/h.c b/i.c top.c .h/z/j.c c.d/k.c].each { |f| File.write(File.join(root, f), "") }
  ["**/*.c", "**/", "**/*/", "*/**/*.c", "**/x/**/*", "a/**", "**", "**/.h", "{a,b}/**/*.c", "**/*"].each do |pt|
    p [pt, Dir.glob(pt, base: root), Dir.glob(pt, File::FNM_DOTMATCH, base: root)]
  end
  Dir.chdir(root) { p Dir.glob("**/*.c"), Dir.glob("./**/*.c"), Dir["**/y/*"], Dir.glob("**/*/", base: "a") }
end
args = Array.new(10, ""); pat = Struct.new(:ary).new(args); args.push(pat, *Array.new(10) { "." * 40 })
def pat.to_path; ary.clear; GC.start; ""; end
p Dir.glob(args)
