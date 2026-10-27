# rspec_api_documentation (2026-10-27, 8): Pathname has no SEPARATOR_LIST / SEPARATOR_PAT (CRuby master)
require "pathname"
p Pathname.constants.sort
p Pathname.const_defined?(:SEPARATOR_PAT)
p [Pathname("/").root?, Pathname("a").root?, Pathname("a//").cleanpath, Pathname("/a/b/").basename, Pathname("/usr/bin/../lib").cleanpath]
p [Pathname("a/b").absolute?, Pathname("/a").absolute?, Pathname("a/b/").parent, Pathname("a").join("b/", "c")]
