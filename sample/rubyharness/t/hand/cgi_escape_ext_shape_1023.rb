# cgi/escape is CRuby's Ruby half (CGI::Escape) plus koruby's stand-in for escape.so (CGI::EscapeExt prepended to
# it and extended into CGI), so the methods, owners and aliases are where CRuby has them; EscapeExt takes its
# argument as StringValue does (nil / Integer: TypeError, #to_str is used).
require "cgi/escape"
p CGI.method(:escapeHTML).owner, CGI::Escape.ancestors, CGI.singleton_class.ancestors.first(3), CGI.method(:h).owner
p CGI.escapeHTML("<a&\"b'>"), CGI.unescapeHTML("&lt;&#233;&#xE9;&amp;&quot;&#39;"), CGI.h("<"), CGI.escape_html(">")
p CGI.escape("a b&é~"), CGI.unescape("a+b%26%C3%A9"), CGI.escapeURIComponent("a b"), CGI.unescape_uri_component("a%20b")
p CGI.escapeElement('<BR><A HREF="u"></A>', "A"), CGI.unescapeElement(CGI.escapeHTML('<BR><A HREF="u"></A>'), ["A"])
p [:escapeHTML, :unescapeHTML, :escape, :unescape, :escapeURIComponent, :unescapeURIComponent].map { |m| (CGI.send(m, nil) rescue $!.message) }
p (CGI.escapeHTML(1) rescue $!.message), CGI.escapeHTML(Struct.new(:to_str).new("<&")), CGI.escapeHTML("<".encode("UTF-16LE")).encoding
p CGI.unescapeHTML("\xE9 &#233; &#xE9; &#945;".dup.force_encoding("ISO-8859-1")).bytes, CGI.unescapeHTML("&#xD800;").bytes
class X; include CGI::Escape; def t = [escapeHTML("<"), h("&")]; end
p X.new.t, X.ancestors.first(3)
p CGI::Escape.instance_methods.sort
