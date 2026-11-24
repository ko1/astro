# Ripper の on_parse_error: 終わりの無い setter の定義は parse.y の文面「setter method cannot be defined in an endless method definition」（prism は「invalid method name; a …」。11/24）
require "ripper"
c = Class.new(Ripper) { define_method(:on_parse_error) { |m| p m } }
c.new("class E; def foo=(v) = v; end").parse
c.new("class E; def []=(k, v) = v; end").parse
c.new("class E; def ==(o) = true; end").parse
