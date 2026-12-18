# frozen_string_literal: true
# koruby's stand-in for CRuby's cgi/escape.so (`require 'cgi/escape.so'`): CGI::EscapeExt in front of CGI::Escape,
# as escape.so puts it.  Its methods take their argument as StringValue does; escapeHTML runs on koruby's C builtin
# (ERB::Util / Rails' html_escape) and the rest hand the String to the Ruby of cgi/escape.rb.
class CGI
  module Escape; end
  module EscapeExt # :nodoc:
    def self.__str(v) # :nodoc:
      return v if v.is_a?(String)
      s = String.try_convert(v)
      raise TypeError, "no implicit conversion of #{Kernel.__cname(v)} into String" unless s
      s
    end
    def escapeHTML(string)
      # EXPERIMENT CGIESC1: the usual argument (a String, ASCII-compatible) is one C call, as in escape.so
      s = __cgi_html_escape_fast(string) and return s
      string = EscapeExt.__str(string)
      string.encoding.ascii_compatible? ? __cgi_html_escape(string) : super(string)
    end
    def unescapeHTML(string) = super(EscapeExt.__str(string))
    def escapeURIComponent(string) = super(EscapeExt.__str(string))
    def unescapeURIComponent(string, *rest) = super(EscapeExt.__str(string), *rest)
    def escape(string) = super(EscapeExt.__str(string))
    def unescape(string, *rest) = super(EscapeExt.__str(string), *rest)
    alias escape_uri_component escapeURIComponent
    alias unescape_uri_component unescapeURIComponent
  end
  Escape.prepend EscapeExt  # escape.so's order: CGI already extends Escape, so this extend finds EscapeExt in its chain and skips it
  extend EscapeExt
end
