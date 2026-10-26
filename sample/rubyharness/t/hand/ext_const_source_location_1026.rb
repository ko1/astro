# a constant CRuby's extension library defines in C: [<its file>, 0] (irb's show_source: "Defined in binary file")
require "io/console"
require "etc"
[[IO, :ConsoleMode], [Encoding, :UTF_8], [Encoding, :EUC_JP], [Etc, :SC_ARG_MAX], [Object, :Etc]].each do |m, c|
  loc = m.const_source_location(c)
  p [m, c, loc.size, loc[1], loc[0].match?(%r{io/console|encdb|etc})]
end
p Object.const_source_location(:String)
p Object.const_source_location(:Comparable)
X = 1
p Object.const_source_location(:X)
p Object.const_source_location(:NoSuch)
