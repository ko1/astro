# A path in default_internal (-EUTF-8:EUC-JP) goes to the system call converted to default_external (the filesystem's on
# Linux): open("\xA4\xA2" in EUC-JP) finds the file made as "あ" (test_dir_m17n's extutf8_inteucjp); with no
# default_internal a path keeps its bytes (test_filename_as_bytes_extutf8)
require "tmpdir"
require "rbconfig"
Dir.mktmpdir do |d|
  run = ->(opt, src) { IO.popen([RbConfig.ruby, opt, "-e", src], chdir: d, err: [:child, :out], &:read) }
  run.("-EUTF-8", 'File.open("あ", "w") {}; File.open("\xc2\xa1".dup.force_encoding("utf-8"), "w") {}')
  puts run.("-EUTF-8:EUC-JP", 'f = "\xA4\xA2".dup.force_encoding("euc-jp"); open(f) { |io| p [:opened, io.path.encoding] }; p File.exist?(f), File.size(f), Dir.entries(".").include?(f)')
  puts run.("-EUTF-8", 'f = "\xc2\xa1".dup.force_encoding("euc-jp"); open(f) { p :bytes_opened }; p File.exist?(f)')
end
