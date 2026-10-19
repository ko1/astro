# the main script's SyntaxError goes through a SyntaxError#detailed_message a -r library redefined (path = the script)
require "tmpdir"; require "rbconfig"
Dir.mktmpdir do |d|
  File.write(File.join(d, "detail.rb"), <<~'R')
    class SyntaxError
      def detailed_message(**)
        STDERR.puts "\npath=#{File.basename(path)}\n"
        "<#{super}>\n<detail.rb>"
      end
    end
  R
  File.write(File.join(d, "main.rb"), "1+\n")
  out = IO.popen([RbConfig.ruby, "-r", File.join(d, "detail.rb"), File.join(d, "main.rb")], err: [:child, :out], &:read)
  puts out.gsub(d, "D")
  p $?.exitstatus
end
