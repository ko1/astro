# require / load: bare "foo.so" feature entries, frozen $LOADED_FEATURES, main.private in a wrapped load (2026-10-17)
lp = $LOAD_PATH.dup; lf = $LOADED_FEATURES.dup; $LOAD_PATH.clear; $LOADED_FEATURES.replace(["foo.so", "a/foo.rb", "b/foo.rb"]); r = (require "foo" rescue $!); $LOAD_PATH.replace(lp); $LOADED_FEATURES.replace(lf); p r
require "rbconfig"
puts IO.popen([RbConfig.ruby, "-e", '$LOADED_FEATURES.freeze; begin; require "erb"; rescue RuntimeError => e; puts e.message; end'], &:read)
require "tmpdir"
Dir.mktmpdir do |d|
  File.write("#{d}/w1.rb", "def foo3; :foo; end\nprivate :foo3\n")
  $VERBOSE = nil; p load("#{d}/w1.rb", true); $VERBOSE = false
  p Object.private_method_defined?(:foo3), (foo3 rescue $!.class)
end
