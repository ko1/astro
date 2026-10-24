# defined?(A::B) written inside a namespace resolves A lexically, as `A::B` itself does (shrine's
# `defined?(Storage::FileSystem)` inside Shrine::Plugins::RackResponse::FileBody; koruby looked A up as a top-level
# name).  An undefined A is nil without const_missing; a private B is nil; the top level is unchanged.
class Shr
  module Storage; class FileSystem; end; P = 1; private_constant :P; end
  module Plugins
    module RR
      class FileBody
        def path = defined?(Storage::FileSystem)
        def miss = defined?(Nope::X)
        def priv = defined?(Storage::P)
        def deep = defined?(Storage::FileSystem::Zz)
      end
    end
  end
  def self.const_missing(n) = raise("const_missing #{n}")
end
f = Shr::Plugins::RR::FileBody.new
p f.path, f.miss, f.priv, f.deep
p defined?(Shr::Storage), defined?(Storage::FileSystem), defined?(Comparable::X), defined?(File::SEPARATOR)
o = Object.new
class << o; Z = 1; def z = defined?(Shr::Storage); end
p o.z
