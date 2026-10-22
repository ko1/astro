# Generate ruby_prism/ — prism's Ruby library under the Ruby::Prism namespace, as CRuby ships it
# (lib/ruby/prism*).  CRuby's tool/sync_default_gems.rb rewrites the upstream `Prism` code on sync;
# this applies the same rewrite to the pinned submodule (prism/lib, after templates/template.rb) and
# to koruby's stand-in for the C extension (lib/ruby/prism/prism.rb → ruby/prism/prism.rb).
#
#   ruby tools/gen_ruby_prism.rb <koruby_precise dir> <out dir>
require "fileutils"

src, out = ARGV
abort "usage: gen_ruby_prism.rb SRC OUT" unless src && out

NAMESPACE = "Ruby::Prism"
def rewrite(s)   # tool/sync_default_gems.rb: prism_rewrite_ruby
  s = s.gsub(/\b(require|autoload\s+:\w+,)(\s*)(["'])prism(?=["'\/])/) { "#{$1}#{$2}#{$3}ruby/prism" }
  s.gsub(/(?<![\w:])(::)?Prism\b/) { "#{$1}#{NAMESPACE}" }
end

tmp = "#{out}.tmp"
FileUtils.rm_rf(tmp)
lib = File.join(src, "prism", "lib")
files = Dir.glob("prism.rb", base: lib) + Dir.glob("prism/**/*.rb", base: lib)
abort "no prism library under #{lib} (run templates/template.rb)" unless files.include?("prism/node.rb")
files.each do |rel|
  dst = File.join(tmp, "ruby", rel)
  FileUtils.mkdir_p(File.dirname(dst))
  File.binwrite(dst, rewrite(File.binread(File.join(lib, rel))))
end
File.binwrite(File.join(tmp, "ruby", "prism", "prism.rb"), rewrite(File.binread(File.join(src, "lib", "ruby", "prism", "prism.rb"))))
FileUtils.rm_rf(out)
File.rename(tmp, out)
puts "#{files.size + 1} files -> #{out}"
