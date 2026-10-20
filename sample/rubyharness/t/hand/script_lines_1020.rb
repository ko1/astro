# SCRIPT_LINES__: while it is a Hash, each file load / require reads goes in as its lines, in the file's encoding
require "tmpdir"
Dir.mktmpdir do |d|
  File.write("#{d}/sl1020.rb", "x = 1\ny = 2\n")
  File.binwrite("#{d}/sl1020e.rb", "# -*- coding: euc-jp -*-\nz = 3\n")
  Object.const_set(:SCRIPT_LINES__, {})
  load "#{d}/sl1020.rb"; load "#{d}/sl1020e.rb"; require "#{d}/sl1020.rb"
  p SCRIPT_LINES__.transform_keys { File.basename(_1) }, SCRIPT_LINES__.values.map { |ls| ls.map(&:encoding).uniq }
  Object.send(:remove_const, :SCRIPT_LINES__)
  load "#{d}/sl1020.rb"
  p defined?(SCRIPT_LINES__)
end
