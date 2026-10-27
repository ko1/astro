# pathutil (2026-10-27, 13): the core Pathname is there from the start (pathname.so), but find / rmtree / mktmpdir come
# from lib/pathname.rb, which only `require "pathname"` loads (pathutil's spec makes one example per Pathname method)
p %i[find rmtree].map { |m| Pathname.method_defined?(m) }, Pathname.respond_to?(:mktmpdir)
p Pathname("a/b").sub("b", "c"), Pathname("x").join("y")
p require("pathname.so")
p require("pathname"), require("pathname")
p %i[find rmtree].map { |m| Pathname.method_defined?(m) }, Pathname.respond_to?(:mktmpdir)
p $LOADED_FEATURES.grep(/pathname/).map { |f| File.basename(f) }
Pathname.mktmpdir do |d|
  (d + "x/y").mkpath
  p d.find.map { |e| e.relative_path_from(d).to_s }.sort
  p (d + "x").rmtree.equal?(nil), d.children
end
