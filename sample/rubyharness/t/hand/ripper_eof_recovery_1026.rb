# a syntax error at the end of the input: the calls read before it are still reduced (actionview's RipperTracker
# finds `render layout: ... do` in an ERB tag's compiled source that has no `end`)
require "ripper"
class Calls < Ripper
  def initialize(*) = (super; @calls = [])
  attr_reader :calls
  def on_command(name, *a) = (@calls << [:command, name]; super)
  def on_fcall(name, *a) = (@calls << [:fcall, name]; super)
  def on_ident(t) = t
  def on_parse_error(m) = (@calls << [:error]; nil)
end
["render layout: 'messages/layout' do\n", "x = 1\nrender(layout: 'a') do\n", "foo 1\nbar(2) {\n",
 "@output_buffer.append=( render layout: 'messages/layout' do @output_buffer.safe_append='\n'.freeze\n",
 "render 'a'\nrender 'b'\n"].each do |src|
  r = Calls.new(src)
  r.parse
  p [src, r.calls.sort_by(&:to_s), r.error?]
end
