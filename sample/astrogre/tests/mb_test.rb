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
  # step 2: \w, \b, POSIX brackets, \p{...}, /i from the encoding's tables (agre_mbctype.h)
  ["\\w+",      ["アabc_1イ", "ソ\\x", "ｱｲa", "ァ@x"]],
  ["\\W+",      ["abアイ!c", "ｱｲa", "a丂b"]],
  ["[\\w]+",    ["アab_イ", "ｱa"]],
  ["[\\W]+",    ["abアイ!c"]],
  ["[^\\w]+",   ["abアイ!c", "aｱb"]],
  ["[\\w\\d]+ア", ["xx1ア"]],
  ["(?u)\\w+",  ["アabcイ!", "!ｱア"]],
  ["(?u)\\W+",  ["アa! イ"]],
  ["(?u)[\\w]+", ["アabcイ!"]],
  ["(?u)[^\\w]+", ["アa! イ"]],
  ["(?u)\\d+",  ["１２3"]],
  ["(?a)\\w+",  ["アabcイ"]],
  ["\\bx",      ["ァx", "ーx", "@x", "ア@x", "ソx", "ｱx", " x"]],
  ["\\Bx",      ["ァx", "ーx", "@x", "ア@x", "ソx", "ｱx", " x"]],
  ["x\\b",      ["xア", "x@", "x", "xｱ", "x "]],
  ["\\b",       ["アa b", "@ア@", "ー[", ""]],
  ["\\B",       ["アa b", "@ア@", "ー["]],
  ["\\bア\\b", ["アア", " ア ", "@ア@", "ーアー"]],
  ["[[:alpha:]]+", ["アabcイ", "éa", "ｱa"]],
  ["[[:^alpha:]]+", ["アabcイ", "aéa"]],
  ["[[:word:]]+", ["!アab_ｱ!", "!!"]],
  ["[[:^word:]]+", ["!アab_ｱ!"]],
  ["[[:graph:]]+", ["a ア　b"]],
  ["[[:print:]]+", ["a ア　b\n"]],
  ["[[:punct:]]+", ["ア!、。?"]],
  ["[[:space:]]+", ["ア　 \tイ"]],
  ["[[:upper:][:digit:]]+", ["aＡB1ア"]],
  ["(?a)[[:word:]]+", ["!アab_ｱ!"]],
  ["(?a)[[:^word:]]+", ["!アab_ｱ!"]],
  ["(?a)[[:graph:]]+", ["a ア　b"]],
  ["\\p{Hiragana}+", ["カタカナとひらがなゝ"]],
  ["\\p{Katakana}+", ["ｱｲアイヴ", "ひら"]],
  ["\\p{Han}+",  ["漢字かな丂々", "かな"]],
  ["\\P{Han}+",  ["漢字かな丂ab"]],
  ["\\p{^Han}+", ["漢字かな丂ab"]],
  ["\\p{Latin}+", ["abcＡＢＣé!"]],
  ["\\p{Greek}+", ["αβγ ΑΒΓ"]],
  ["\\p{Cyrillic}+", ["абв АБВ ёЁ"]],
  ["\\p{Word}+", ["!アab_ｱ!"]],
  ["\\p{Alpha}+", ["アabcイ"]],
  ["\\p{hiragana}\\p{HAN}", ["あ漢", "ア漢"]],
  ["[\\p{Han}\\p{Hiragana}]+", ["カ漢字とかなカ"]],
  ["[^\\p{Han}]+", ["漢字かなab漢"]],
  ["[\\P{Han}&&[^a]]+", ["漢かなab"]],
  ["\\p{Han}", ["髙﨑", "高崎"]],
  ["(?i)ａ",     ["Ａａ", "A", "a"]],
  ["(?i)Ａ+",    ["ａＡａｂ"]],
  ["(?i)α",     ["Α", "α", "a"]],
  ["(?i)д+",     ["ДдЖ"]],
  ["(?i)ё",      ["Ё"]],
  ["(?i)[ａ-ｃ]+", ["ＡＢＣｄ", "abc"]],
  ["(?i)[^ａ]",  ["Ａａb"]],
  ["(?i)[α-γ]+", ["ΑΒΓΔ"]],
  ["(?i)\\p{Greek}+", ["αΑ"]],
  ["(?i)ア",     ["ヂ", "ア", "ｱ"]],   # ア = 83 41 (A), ヂ = 83 61 (a)
  ["(?i)ヂ",     ["ア", "ヂ"]],
  ["(?i)a",      ["アa", "ア", "ヂA"]],
  ["(?i)アa",    ["アA", "ヂa"]],
  ["(?i)Ｋ",     ["k", "K", "ｋ"]],
  ["(?i)k",      ["Ｋ", "K"]],
  ["(?i:ａ)ｂ",  ["Ａｂ", "ＡＢ"]],
  ["(?i)[[:upper:]]+", ["aＡB"]],
  ["(?i)[^[:lower:]]+", ["aＡBア"]],
]

# Must raise NotImplementedError in a multibyte scheme for now (step 2: the charset).
UNSUPPORTED = ["(?<=ア)イ", "(?<!ア)イ", "\\X", "(?~ア)", "[\\x82]", "\\x82", "\\u3042",
               "(?a)\\bア", "(?i)(ア)\\1"]
# CRuby rejects these in these encodings: astrogre must too (a parse error, not NotImplementedError).
REJECTED = ["\\p{Arabic}", "\\p{L}", "\\p{Any}", "[[:han:]]"]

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

check = lambda do |enc, src, subjects|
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

ENCS.each do |enc|
  CASES.each { |src, subjects| check.(enc, src, subjects) }
  UNSUPPORTED.each do |src|
    re = Regexp.new(src.encode(enc)) rescue next
    begin
      agre_compile(re, enc)
      record.(false, "#{enc} unsupported #{src.inspect}", "compiled; expected NotImplementedError")
    rescue NotImplementedError
      record.(true, "#{enc} unsupported #{src.inspect}")
    end
  end
  REJECTED.each do |src|
    cr = begin
      Regexp.new(src.encode(enc))
      "compiled"
    rescue RegexpError
      "RegexpError"
    end
    ag = begin
      ASTrogre.compile(src.encode(enc), 0)
      "compiled"
    rescue NotImplementedError
      "NotImplementedError"
    rescue ArgumentError
      "RegexpError"
    end
    record.(cr == "RegexpError" && ag == "RegexpError", "#{enc} rejected #{src.inspect}", "ruby=#{cr} astrogre=#{ag}")
  end
end

# UTF-8: a search with no first-byte filter must start only at character heads
# ("アイ".match(/.{3}/) matched from byte 1, actual [1, 6], expected nil; 2026-12-17).
UTF8_CASES = [
  [".{3}",      ["アイ", "アイウ", "😀a", "ア\nイ\r\nウ"]],
  [".{2}",      ["ア\n", "アイウ", "ア\nイ\r\nウ"]],
  [".{2,3}",    ["ア\n", "ア\nイ\r\nウ"]],
  ["(?m:.{3})", ["アイ", "😀a"]],
  ["(?i).{3}",  ["アイ", "😀a"]],
  ["(?>.{2})",  ["ア\n", "アイウ"]],
  [".{2}(?=\\z)", ["ア\nイ\r\nウ"]],
  ["\\X\\X\\X", ["アイ", "😀a"]],
  ["\\X{2}",    ["アイウ", "ア\nイ\r\nウ"]],
  ["(?!ア)",    ["アイ", "aアb", "ア\nイ"]],
  ["(?!ア).",   ["アイ", "アア"]],
  ["[^a]{3}",   ["アイ", "éx"]],
]
UTF8_CASES.each { |src, subjects| check.("UTF-8", src, subjects) }

puts "#{pass}/#{pass + fail} passed#{fail.zero? ? "" : "  (#{fail} failed)"}  [#{AOT ? "aot" : "interp"}]"
exit(fail.zero? ? 0 : 1)
