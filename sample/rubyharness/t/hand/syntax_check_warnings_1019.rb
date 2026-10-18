# -c prints the parse warnings ($VERBOSE as the flags set it) before "Syntax OK"; -W<level> continues a switch cluster
src = "x = 1\ncase x\nwhen 1\nwhen 1\nend\nif x = 2 then end\ndef m\n  a = 1\nend\n"
path = File.join(Dir.pwd, "syntax_check_warnings_tmp_#{$$}.rb")
File.write(path, src)
begin
  ruby = RbConfig.ruby
  %w[-wc -c -W0c -W1c -wW0c].each do |o|
    out = IO.popen([ruby, o, path, err: [:child, :out]], &:read)
    puts "#{o}: #{out.gsub(path, 'F')}"
  end
  puts IO.popen([ruby, "-W0w", "-e", "p $VERBOSE"], &:read)
ensure
  File.delete(path)
end
