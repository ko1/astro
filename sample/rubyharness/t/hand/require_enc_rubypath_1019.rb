# a LoadError names a non-ASCII feature in its own encoding; -S searches RUBYPATH with "~" as $HOME,
# and warns under -w about a directory + name that is too long
["\u{221e}", "\x82\xa0".force_encoding("cp932")].each do |path|
  begin
    require path
  rescue LoadError => e
    p [e.message.end_with?(path), e.message.encoding, e.path.encoding]
  end
end
require "tmpdir"
ruby = RbConfig.ruby
Dir.mktmpdir do |d|
  File.write(File.join(d, "rp1019_script.rb"), "p :found\n")
  out = IO.popen([{ "RUBYPATH" => "~", "HOME" => d }, ruby, "-S", "rp1019_script.rb", err: [:child, :out]], &:read)
  puts out
  out = IO.popen([{ "RUBYPATH" => "~" + "/foo" * 1100, "HOME" => d, "PATH" => "" }, ruby, "-S", "-w", "rp1019_missing", err: [:child, :out]], &:read)
  p out.include?("warning: openpath: pathname too long (ignored)"), out.include?("(LoadError)")
end
