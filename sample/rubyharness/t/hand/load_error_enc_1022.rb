# load of a missing file names it in its own encoding (a Windows-31J path matched with a Windows-31J regexp),
# and require "optionparser" (CRuby's alias file for optparse) loads.
base = "test_load\u{3042 3044}".encode(Encoding::Windows_31J)
begin
  load(File.join("/nonexistent_dir_x", base))
rescue LoadError => e
  p e.message.encoding, e.message.valid_encoding?, e.message =~ /#{base}/, e.path.encoding
end
begin; load "nope_x"; rescue LoadError => e; p e.message, e.path; end
require "optionparser"
p OptionParser.new.is_a?(OptionParser)
