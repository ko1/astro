# jekyll-avatar (2026-10-27, 8): `J::Av::VERSION` / `J::Av.const_get(:VERSION)` does not load J's own
# `autoload :VERSION` (J is only Av's lexical parent) and answer J::VERSION; a bare VERSION inside J still does
require "tmpdir"
Dir.mktmpdir do |d|
  File.write(File.join(d, "kz_v.rb"), "module KzJ; VERSION = :jv; end\n")
  File.write(File.join(d, "kz_y.rb"), "module KzP; Y = :py; end\n")
  $LOAD_PATH.unshift d
  module KzJ; autoload :VERSION, "kz_v"; class Av; def self.bare = VERSION; end; end
  module KzP; autoload :Y, "kz_y"; end
  class KzQ; include KzP; end
  p (KzJ::Av::VERSION rescue $!.class)
  p (KzJ::Av.const_get(:VERSION, false) rescue $!.class)
  p (KzJ::Av.const_get(:VERSION) rescue $!.class)
  p KzJ.autoload?(:VERSION).nil?
  p KzJ::Av.bare
  p [KzQ::Y, KzQ.const_get(:Y)]
end
