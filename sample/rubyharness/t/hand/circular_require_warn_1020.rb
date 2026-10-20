# the circular-require warning lists the require chain ("\tfrom …", outermost first), as CRuby's
require "tmpdir"
Dir.mktmpdir do |d|
  File.write("#{d}/circ_a1020.rb", "require 'circ_a1020'\n")
  File.write("#{d}/main1020.rb", "require 'circ_a1020'\n")
  out = IO.popen([RbConfig.ruby, "--disable-gems", "-w", "-I", d, "#{d}/main1020.rb", err: [:child, :out]], &:read)
  lines = out.gsub(d, "D").lines
  puts lines[0][/warning: loading in progress.*/], lines.grep(/^\tfrom/)
end
