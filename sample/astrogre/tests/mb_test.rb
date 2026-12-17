#!/usr/bin/env ruby
# Multibyte (non-UTF-8) schemes: Shift_JIS / Windows-31J / EUC-JP patterns and
# subjects matched in their own bytes (agre_scheme.h), against CRuby's Regexp.
#
#   ruby tests/mb_test.rb           # interp
#   ruby tests/mb_test.rb --aot     # every pattern baked (native_compile)
#
# Each case is written in UTF-8 here and encoded to every encoding below.
# Compared: the byte offsets of every group of the first match, and the spans
# of all matches (empty matches advance by one character, as Ruby's scan).
# Features the schemes do not have yet must raise NotImplementedError
# (koruby then matches another way); they are listed in UNSUPPORTED.

$LOAD_PATH.unshift File.expand_path("../rubyext", __dir__)
require "astrogre"

AOT = ARGV.include?("--aot")
VERBOSE = ARGV.include?("--verbose")
ENCS = %w[Shift_JIS Windows-31J EUC-JP]

# [pattern, [subjects...]] — UTF-8 source, encoded per encoding.
CASES = [
  # second bytes that look like ASCII: ア = 83 41 ('A'), ソ = 83 5C ('\'), 表 = 95 5C, ポ = 83 7C ('|')
  ["A",          ["アA", "ア", "xアyA", "AアA"]],
  ["\\\\",       ["ソ\\", "ソ", "表x\\"]],
  ["ソ",         ["ソ", "xソy", "\\ソ"]],
  ["表",         ["表", "a表b", "\\表"]],
  ["ポ|x",       ["ポ", "aポ", "x", "|"]],
  ["ア+",        ["アアア", "アA", "AアアB"]],
  ["(ア)\\1",    ["アア", "アAア", "xアアy"]],
  # dot
  [".",          ["ア", "aア", "\n", ""]],
  ["..",         ["アイ", "aア", "アA"]],
  [".A",         ["アA", "アB", "xA", "ア"]],
  ["a.c",        ["aアc", "abc", "aアイc", "a\nc"]],
  ["(?m)a.c",    ["a\nc", "aアc"]],
  [".*A",        ["アAイA", "アイ", "xA\nA"]],
  [".*?A",       ["アAイA", "アイA"]],
  [".+",         ["アイウ\nエ", "\nア"]],
  [".{2}",       ["アイウ", "アa", "a"]],
  [".{1,3}x",    ["アイウエx", "アx", "x"]],
  ["\\A.+\\z",   ["アイ", "ア\n"]],
  ["^.$",        ["ア", "a\nア\nb"]],
  # classes
  ["[アイ]",     ["ウイア", "A", "アA"]],
  ["[アイ]+",    ["ウアイアエ", "AB"]],
  ["[ア-ン]+",   ["かアイウ漢", "ABC", "ヴ"]],
  ["[^ア]",      ["アイ", "アア", "Aア"]],
  ["[^a]+",      ["aアイbc", "aaa"]],
  ["[^a-z]+?b",  ["xアイb", "zb"]],
  ["[a-zア]",    ["Aア", "ZZ", "b"]],
  ["[ｱ-ﾝ]+",     ["アｱｲｳa", "ｶﾞ", "abc"]],
  ["ｱ.ｲ",        ["ｱアｲ", "ｱxｲ"]],
  ["[\\-ア]",    ["-", "ア", "x"]],
  ["[\\ア]",     ["ア", "A"]],
  ["\\ア",       ["ア", "xアy"]],
  ["\\d+",       ["ア123イ", "１２３"]],
  ["\\D+",       ["12アイ3", "123"]],
  ["\\s\\S",     ["a ア", " a"]],
  ["\\S+",       ["  アイ  ", "   "]],
  ["[\\d\\s]+",  ["ア1 2イ", "ア"]],
  ["[^\\d]+",    ["1アイ2", "12"]],
  # groups, alternation, anchors, lookahead, captures
  ["(ア|イ)+(ウ)?", ["アイイウ", "ウ"]],
  ["(?:アイ)+",  ["アイアイア", "イア"]],
  ["ア(?=イ)",   ["アウアイ", "ア"]],
  ["ア(?!イ)",   ["アイアウ", "アイ"]],
  ["(?<n>ア.)\\k<n>", ["アxアx", "アxアy"]],
  ["\\Aア",      ["アイ", "イア"]],
  ["イ\\z",      ["アイ", "イア"]],
  ["$",          ["アイ\nウ"]],
  ["\\R",        ["ア\r\nイ", "アイ"]],
  ["(?x) ア  イ # comment", ["アイ"]],
  ["(?#ソ表コメント)ア", ["ア"]],
  ["x*",         ["アxx", ""]],
  ["(?=ア)",     ["イアウア"]],
  ["\\Gア",      ["アア", "イア"]],
  ["漢字|かな",  ["ひらがなと漢字", "カタカナ"]],
  # EUC-JP JIS X 0212 (3 bytes, codes past U+10FFFF); not in Shift_JIS, so skipped there
  ["[^a]",       ["éÉ", "aé"]],
  ["[^a]+",      ["aéÉb"]],
  ["[é-ü]+",     ["xéÉüy", "abc"]],
  ["[é]",        ["Éé"]],
  ["\\S+",       ["é É"]],
  ["[^ア]+",     ["アéア"]],
]

# Must raise NotImplementedError in a multibyte scheme for now (step 2: the charset).
UNSUPPORTED = ["\\w", "\\W+", "(?i)a", "\\bア", "(?<=ア)イ", "(?<!ア)イ", "[[:alpha:]]", "\\p{Alpha}",
               "\\X", "(?~ア)", "[\\x82]", "\\x82", "\\u3042"]

def ruby_first(re, s)
  md = re.match(s)
  md && (0...md.size).map { |i| md.byteoffset(i).then { |b, e| b && [b, e] } }
end

def ruby_all(re, s)
  out = []
  pos = 0
  while pos <= s.bytesize && (i = s.byteindex(re, pos))
    md = $~
    b, e = md.byteoffset(0)
    out << [b, e]
    pos = if e > b then e
          elsif e < s.bytesize then e + s.byteslice(e..).chr.bytesize
          else e + 1
          end
  end
  out
end

# From the source String in `enc` (a Regexp of ASCII-only source is US-ASCII: it matches in the
# subject's encoding, as here).
def agre_compile(re, enc)
  src = re.source.dup.force_encoding(enc)
  AOT ? ASTrogre.native_compile(src, re.options) : ASTrogre.compile(src, re.options)
end

pass = fail = 0
record = lambda do |ok, tag, msg = nil|
  if ok then pass += 1; puts "  ok    #{tag}" if VERBOSE
  else fail += 1; puts "  FAIL  #{tag}#{msg && ": #{msg}"}"
  end
end

ENCS.each do |enc|
  CASES.each do |src, subjects|
    begin
      esrc = src.encode(enc)
    rescue EncodingError
      next
    end
    re = Regexp.new(esrc)
    begin
      ag = agre_compile(re, enc)
    rescue NotImplementedError, ArgumentError => e
      record.(false, "#{enc} #{src.inspect}", "compile: #{e.message.b.inspect}")
      next
    end
    subjects.each do |subj|
      begin
        s = subj.encode(enc)
      rescue EncodingError
        next
      end
      tag = "#{enc} /#{src}/ =~ #{subj.inspect}"
      exp = ruby_first(re, s)
      got = ag._match_offsets(s)
      got = got && got.map { |pr| pr && [pr[0], pr[1]] }
      record.(exp == got, tag, "ruby=#{exp.inspect} astrogre=#{got.inspect}")
      exp_all = ruby_all(re, s)
      got_all = ag._match_all_offsets(s)
      record.(exp_all == got_all, "#{tag} (all)", "ruby=#{exp_all.inspect} astrogre=#{got_all.inspect}")
    end
  end
  UNSUPPORTED.each do |src|
    re = Regexp.new(src.encode(enc)) rescue next
    begin
      agre_compile(re, enc)
      record.(false, "#{enc} unsupported #{src.inspect}", "compiled; expected NotImplementedError")
    rescue NotImplementedError
      record.(true, "#{enc} unsupported #{src.inspect}")
    end
  end
end

puts "#{pass}/#{pass + fail} passed#{fail.zero? ? "" : "  (#{fail} failed)"}  [#{AOT ? "aot" : "interp"}]"
exit(fail.zero? ? 0 : 1)
