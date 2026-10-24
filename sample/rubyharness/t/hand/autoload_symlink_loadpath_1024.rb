# A $LOAD_PATH entry through a symlink (GEM_HOME -> ...): requiring the file an autoload names must not set the
# autoload off again from inside that file (koruby warned "loading in progress, circular require" under -w; i18n)
require "tmpdir"
Dir.mktmpdir do |d|
  Dir.mkdir("#{d}/lib")
  Dir.mkdir("#{d}/lib/acsym")
  File.write("#{d}/lib/acsym.rb", "module Acsym\n  autoload :Base, \"acsym/base\"\nend\n")
  File.write("#{d}/lib/acsym/base.rb", "module Acsym\n  module Base\n    def self.hi = :hi\n  end\nend\n")
  File.symlink("#{d}/lib", "#{d}/lnk")
  $LOAD_PATH.unshift "#{d}/lnk"
  warns = []
  Warning.singleton_class.prepend(Module.new { define_method(:warn) { |m, **| warns << m } })
  v, $VERBOSE = $VERBOSE, true
  require "acsym"
  p require("acsym/base")
  $VERBOSE = v
  p Acsym::Base.hi, Acsym.autoload?(:Base)
  p warns.grep(/circular/)
end
