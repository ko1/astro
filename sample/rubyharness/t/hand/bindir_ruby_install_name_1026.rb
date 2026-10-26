# an installed Ruby: bindir has `ruby`, and Gem.ruby / RbConfig.ruby run this interpreter
require "rbconfig"
p RbConfig::CONFIG["ruby_install_name"]
p File.basename(RbConfig.ruby)
p File.executable?(RbConfig.ruby)
p IO.popen([RbConfig.ruby, "-e", "print 1 + 1"], &:read)
