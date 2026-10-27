# jira-ruby / auth-sanitizer (2026-10-27, 9): a file module_eval'd into a Module.new's namespace defines its modules
# and constants there and reads them back lexically, not in the first module of the same name
SRC = "module Sanitizer\n  module Version\n    VERSION = '0.2.5'\n  end\n  VERSION = Version::VERSION\n" \
      "  class << self\n    def v = VERSION\n    def vv = Version::VERSION\n  end\n  def self.blk = [1].map { VERSION }.first\nend\n"
SRC0 = "module Sanitizer\n  module Version\n  end\n  VERSION = :old\nend\n"
n0 = Module.new; a0 = Module.new; n0.const_set(:Auth, a0); a0.module_eval(SRC0, "v0.rb", 1)
n1 = Module.new; a1 = Module.new; n1.const_set(:Auth, a1)
p (a1.module_eval(SRC, "v.rb", 1) rescue $!.class)
p [(a1::Sanitizer::VERSION rescue $!.class), a0::Sanitizer::VERSION, a0::Sanitizer::Version.constants]
p [a1::Sanitizer.v, a1::Sanitizer.vv, a1::Sanitizer.blk]

module KzLd; module Loader; FILES = [:mine].freeze; end; end
module KzOther; class Loader; end; end
ns = Module.new
ns.module_eval("module KzLd2\n  module Loader\n    FILES = [:anon].freeze\n    class << self\n      def files = FILES\n    end\n  end\nend\n")
p ns::KzLd2::Loader.files

# a block written at top level / in a class body, run elsewhere, keeps its own lexical scope
k = Class.new { KZ_TOP = 1 }
p [Object.const_defined?(:KZ_TOP), k.const_defined?(:KZ_TOP, false)]
module KzM; [1].each { KZ_IN = 2 }; end
p KzM.const_defined?(:KZ_IN, false)

# renamed by a later constant assignment (OAuth::AUTH_SANITIZER = ns::Auth::Sanitizer): its methods' lexical scope stays
SRC2 = "module San2\n  class Thing; end\n  module Inits\n    def mk = Thing.new\n  end\nend\n"
n2 = Module.new; a2 = Module.new; n2.const_set(:Auth, a2); a2.module_eval(SRC2, "s2.rb", 1)
module KzOA; end
KzOA.const_set(:SAN, a2::San2)
o2 = Object.new.extend(KzOA::SAN::Inits)
p [KzOA::SAN.name, (o2.mk.class.name rescue $!.class)]
