#!/usr/bin/env ruby
# Ruby-driven test suite for the astrogre engine, exercised through
# the `are` CLI.  Three layers, all using Ruby's own Regexp / String /
# system grep as ground truth so we don't have to maintain expected
# values manually:
#
#   1. Engine-level (--dump): parse a regex, check the AST shape we
#      expect (smoke tests for parser / lower).
#   2. CLI-level: run `./are/are [flags] -e PATTERN file` and diff
#      against `grep [flags] PATTERN file` byte-for-byte.
#   3. Ruby-vs-engine: build a small corpus, run the same regex in
#      Ruby and via the engine's CLI, compare matched lines / counts.
#
# Run: ruby tests/run.rb
# Optional: ruby tests/run.rb --verbose

require "tmpdir"
require "open3"
require "fileutils"

ROOT = File.expand_path("..", __dir__)
ARE  = File.join(ROOT, "are", "are")
GREP = ENV["GREP"] || "/usr/bin/grep"

VERBOSE = ARGV.include?("--verbose")

class Counter
  attr_reader :pass, :fail
  def initialize; @pass = 0; @fail = 0; end
  def ok!(name)
    @pass += 1
    puts "  ok    #{name}" if VERBOSE
  end
  def fail!(name, msg)
    @fail += 1
    puts "  FAIL  #{name}: #{msg}"
  end
  def report
    total = @pass + @fail
    puts "\n#{@pass}/#{total} passed#{@fail.zero? ? "" : "  (#{@fail} failed)"}"
    @fail.zero?
  end
end

C = Counter.new

# Run a command, return [stdout, stderr, exit_status].
def run(*cmd)
  Open3.capture3(*cmd)
end

# ---------------------------------------------------------------------
# Layer 1: engine — pattern parses + dumps without crashing
# ---------------------------------------------------------------------

ENGINE_PATTERNS = [
  # literals
  "/foo/", "/Hello, World!/", "/abc123/",
  # anchors
  '/\Afoo/', '/foo\z/', '/foo\Z/', "/^foo/", '/foo$/',
  '/\bword\b/', '/\Bin\B/',
  # classes
  "/[a-z]/", "/[^0-9]/", '/\d+/', '/\w+/', '/\s+/',
  '/[\d\.]+/', "/[a-zA-Z_][a-zA-Z0-9_]*/",
  # quantifiers
  "/a*/", "/a+/", "/a?/", "/a{3}/", "/a{2,5}/", "/a{2,}/",
  "/a*?/", "/a+?/", "/a??/",
  # alternation
  "/cat|dog/", "/(cat|dog|bird)/",
  # groups
  "/(foo)+/", "/(?:foo)+/", '/(?<name>\d+)/',
  # backref
  '/(\w+)\s+\1/',
  # lookaround
  "/foo(?=bar)/", "/foo(?!bar)/",
  # flags
  "/Hello/i", "/a.c/m", "/a b c/x",
  # UTF-8 literals
  "/é+/", "/.*/",
  # combined
  '/^static\s+(\w+)\s*\(/', '/(\d+)\.(\d+)\.(\d+)/',
]

ENGINE_PATTERNS.each do |pat|
  out, err, st = run(ARE, "--dump", pat)
  if st.success? && !out.empty?
    C.ok!("engine parse #{pat}")
  else
    C.fail!("engine parse #{pat}", "exit=#{st.exitstatus} err=#{err.strip}")
  end
end

# ---------------------------------------------------------------------
# Layer 2: CLI vs grep — byte-identical output across many flag combos
# ---------------------------------------------------------------------

# Build a small corpus that exercises a lot of edge cases.
CORPUS = <<~CORPUS.dup
  static int hello;
  static const char *world = "static";
  inline void run(void);
  /* comment with static keyword */
   indented static line
  STATIC int upper;
  int main(void) {
      printf("hello\\n");
      return 0;
  }
  void func(int x) {}
  // line with no static
  static_var = 1;
  not-static
  prefix.static
  static
CORPUS

corpus_file = File.join(Dir.tmpdir, "astrogre_test_corpus.txt")
File.write(corpus_file, CORPUS)

# A variety of (description, flags, pattern) triples.  Each runs through
# both `astrogre` and `grep -E` and we compare stdout + exit-class
# (matched / no-match / error).
CLI_CASES = [
  ["literal",                [],            "static"],
  ["case-insensitive",       %w[-i],        "STATIC"],
  ["count",                  %w[-c],        "static"],
  ["invert",                 %w[-v],        "static"],
  ["whole-word",             %w[-w],        "static"],
  ["fixed-string",           %w[-F],        "static"],
  ["files-with-matches",     %w[-l],        "static"],
  ["files-without-match",    %w[-L],        "nonexistent"],
  ["only-matching",          %w[-o],        "static"],
  ["line-numbers",           %w[-n],        "static"],
  ["whole-line",             %w[-x],        "static"],
  ["max-count",              %w[-m 3],      "static"],
  ["max-count + count",      %w[-c -m 3],   "static"],
  ["context-after",          %w[-A 1],      "STATIC"],
  ["context-before",         %w[-B 1],      "STATIC"],
  ["context-both",           %w[-C 2],      "STATIC"],
  ["NUL separator + -l",     %w[-Z -l],     "static"],
  ["regex anchor ^",         [],            "^static"],
  ["regex anchor $",         [],            "static$"],
  ["regex alt",              [],            "static|inline"],
  ["regex class",            [],            "[A-Z]+"],
  ["regex class-rep",        [],            "[0-9]+"],
  ["regex \\b",              [],            '\bstatic\b'],
  ["regex group",            %w[-E],        '(static|inline) +(int|void)'],
  ["no match",               [],            "ZZZNOMATCH"],
  ["no match -c",            %w[-c],        "ZZZNOMATCH"],
]

CLI_CASES.each do |name, flags, pat|
  # `are` defaults to including the filename when a path is given
  # (rg / ag convention).  GNU grep doesn't, when there's a single
  # named file.  Force-suppress with -h on the are side so the
  # byte-equality test stays meaningful — none of the test cases
  # care about file-prefixing.  -l / -L produce only filenames so
  # are passes them through regardless of -h.
  a_out, _, a_st = run(ARE, "-h", *flags, "-e", pat, corpus_file)
  # grep: prepend -E unless -F is in play (they're mutually exclusive).
  grep_flags = flags.dup
  grep_flags = ["-E"] + grep_flags unless grep_flags.include?("-F") || grep_flags.include?("-E")
  g_out, _, g_st = run(GREP,     *grep_flags, pat, corpus_file)
  outcome = ->(st) { st.exitstatus < 2 ? (st.exitstatus == 0 ? :match : :no_match) : :error }
  if outcome.call(a_st) != outcome.call(g_st)
    C.fail!("CLI #{name} `#{pat}`", "exit class differs are=#{a_st.exitstatus} grep=#{g_st.exitstatus}")
    next
  end
  if a_out != g_out
    C.fail!("CLI #{name} `#{pat}`", "stdout differs (are #{a_out.bytesize} bytes, grep #{g_out.bytesize} bytes)")
    if VERBOSE
      puts "    --- are ---";  puts a_out.lines.first(5).join
      puts "    --- grep ---"; puts g_out.lines.first(5).join
    end
  else
    C.ok!("CLI #{name} `#{pat}`")
  end
end

# ---------------------------------------------------------------------
# Layer 3: Ruby Regexp vs the engine — match / no-match should agree
# on many random patterns + inputs.  Captures aren't compared (output
# format differs); we just check that the line-level decision matches.
# ---------------------------------------------------------------------

RUBY_CASES = [
  # [pattern_str, [inputs that must match], [inputs that must NOT match]]
  ['hello',          ["hello world", "say hello"],  ["world", "hellp"]],
  ['^foo$',          ["foo"],                       ["foox", "xfoo"]],
  ['\d+',            ["abc 123", "x42"],            ["abc", "..."]],
  ['[A-Z]{3,}',      ["HELLO", "ABCdef"],           ["abc", "Ab"]],
  ['(cat|dog) food', ["cat food", "dog food yum"],  ["fish food", "catfood"]],
  ['\b\w+\b',        ["one two", "x"],              [""]],
  ['(\w+)@(\w+)',    ["a@b", "user@host"],          ["@only", "user@", "noat"]],
  ['^\s*#',          ["  # comment", "#root"],      ["x #", "no leading"]],
  ['\.(c|h)$',       ["main.c", "head.h"],          ["main.cpp", "data.txt"]],
  ['\Aint\s+\w+',    ["int x", "int  count = 0"],   [" int x", "uint x"]],
  # quantifier edge cases
  ['a{3}',           ["aaa", "aaaa", "xaaaay"],     ["aa", "a"]],
  ['a{0,2}b',        ["b", "ab", "aab"],            ["nothing here", "ccc"]],
  ['^.{5}$',         ["12345", "abcde"],            ["1234", "123456"]],
  # backref
  ['^(.+)\1$',       ["abab", "xx"],                ["abc", "abab "]],
  # alternation precedence
  ['a|b+',           ["a", "bbb", "ax"],            ["c", ""]],
  ['^(yes|no)$',     ["yes", "no"],                 ["yesx", "maybe"]],
  # literal w/ special chars
  ['.+\.txt$',       ["readme.txt", "a.txt"],       ["readmetxt", "a.txt2"]],
  ['\$\d+',          ["price $100"],                ["100", "$x"]],
  # UTF-8 basics
  ['é+',             ["héllo", "café"],             ["hello"]],
  # hex / unicode escapes
  ['\x41\x42',       ["AB", "xABx"],                ["ab", "AC"]],
  # group with quantifier
  ['(\d+\.){3}\d+',  ["192.168.1.1", "10.0.0.1"],   ["1.2.3", "1..2.3.4"]],
  # alternation with anchors
  ['^(GET|POST|PUT)\s',  ["GET /index", "POST /api"],  ["DELETE /x", "Get /lower"]],
]

RUBY_CASES.each_with_index do |(pat, yes_inputs, no_inputs), i|
  ruby_re = Regexp.new(pat)

  yes_inputs.each do |inp|
    # Ground truth: Ruby says it matches.
    raise "Ruby disagrees: #{pat.inspect} should match #{inp.inspect}" unless ruby_re =~ inp

    # are via stdin.
    out, _, st = Open3.capture3(ARE, "-q", "-e", pat, stdin_data: inp)
    if st.exitstatus == 0
      C.ok!("Ruby vs are yes #{pat.inspect} / #{inp.inspect}")
    else
      C.fail!("Ruby vs are yes #{pat.inspect} / #{inp.inspect}",
              "are exit=#{st.exitstatus} (Ruby matched)")
    end
  end

  no_inputs.each do |inp|
    raise "Ruby disagrees: #{pat.inspect} should NOT match #{inp.inspect}" if ruby_re =~ inp
    out, _, st = Open3.capture3(ARE, "-q", "-e", pat, stdin_data: inp)
    if st.exitstatus == 1
      C.ok!("Ruby vs are no  #{pat.inspect} / #{inp.inspect}")
    else
      C.fail!("Ruby vs are no  #{pat.inspect} / #{inp.inspect}",
              "are exit=#{st.exitstatus} (Ruby did not match)")
    end
  end
end

# ----------------------------------------------------------------------
# 4. Compiled code (docs/sample_cli.md): --plain, --aot-compile [--run], the default auto-load, --compiled-only,
#    a store another build stamped, --build OUT [--aot-compile].  Each output must equal --plain's.
# ----------------------------------------------------------------------
puts "== compiled code modes" if VERBOSE
Dir.mktmpdir("are_cs") do |d|
  are = ->(*a) { Open3.capture3(ARE, "-j", "1", *a, chdir: d) }
  chk = ->(name, cond, msg = "") { cond ? C.ok!(name) : C.fail!(name, msg) }
  pat = "static|return"
  plain, _, pst = are.("--plain", "-n", "-e", pat, corpus_file)
  o, _, st = are.("--aot-compile", "-n", "-e", pat)
  ver = File.join(d, "code_store", "version")
  chk.("--aot-compile bakes without searching", st.exitstatus == 0 && o.empty? && File.exist?(ver), "exit=#{st.exitstatus} out=#{o.bytesize}")
  o, _, st = are.("-n", "-e", pat, corpus_file)
  chk.("default run loads the store", st.exitstatus == pst.exitstatus && o == plain)
  o, e, st = are.("--compiled-only", "-n", "-e", pat, corpus_file)
  chk.("--compiled-only on a baked pattern", st.exitstatus == pst.exitstatus && o == plain, e)
  _, _, st = are.("--compiled-only", "-n", "-e", "never_baked_xyz", corpus_file)
  chk.("--compiled-only on an unbaked pattern exits 2", st.exitstatus == 2, "exit=#{st.exitstatus}")
  o, _, st = are.("--aot-compile", "--run", "-n", "-e", "inline", corpus_file)
  ref, _, rst = are.("--plain", "-n", "-e", "inline", corpus_file)
  chk.("--aot-compile --run searches", st.exitstatus == rst.exitstatus && o == ref)
  File.write(ver, "1234\n")   # a store another build stamped
  o, _, st = are.("-n", "-e", pat, corpus_file)
  chk.("a store of another build is not used", st.exitstatus == pst.exitstatus && o == plain)
  chk.("a store of another build is not cleared by a search", File.read(ver) == "1234\n" && File.exist?(File.join(d, "code_store", "all.so")))
  _, _, st = are.("--compiled-only", "-n", "-e", pat, corpus_file)
  chk.("--compiled-only on a store of another build exits 2", st.exitstatus == 2, "exit=#{st.exitstatus}")
  [%w[--pg-compile], %w[--plain --aot-compile], %w[--build x --run]].each do |fl|
    _, _, st = are.(*fl, "-e", pat, corpus_file)
    chk.("#{fl.join(" ")} exits 2", st.exitstatus == 2, "exit=#{st.exitstatus}")
  end
  [[], ["--aot-compile"]].each do |fl|
    exe = File.join(d, "built")
    FileUtils.rm_f(exe)
    _, e, st = are.("--build", exe, *fl, "-n", "-e", pat)
    o, _, st2 = Open3.capture3(exe, corpus_file, chdir: d) if st.exitstatus == 0
    chk.("--build #{fl.join(" ")}", st.exitstatus == 0 && st2&.exitstatus == pst.exitstatus && o == plain, e)
  end
end

# ----------------------------------------------------------------------
# 5. Shift_JIS / Windows-31J / EUC-JP documents (--encoding): the pattern is typed in UTF-8.  The ground truth is
#    Ruby's Regexp in that encoding (the printed lines must be the document's bytes); ripgrep -E (RG=path) is
#    compared too, except for \w, which Ruby keeps ASCII-only outside Unicode.  Run plain and with --aot-compile.
# ----------------------------------------------------------------------
puts "== Shift_JIS / EUC-JP" if VERBOSE
RG = ENV["RG"]
JA_LINES = ["ア", "アア", "AB", "ｶﾅ abc", "日本語_word1", "漢字テスト", "ＡＢＣ ａｂｃ", "表示", "会議の資料",
            "あい", "ソフト\\x", "△印", "plain ascii", "ﾃｽﾄ半角", "ポイント|x"]
JA_CASES = [   # [pattern, -i?, compare with rg?]  "A" / "Aア" / "△" / "\\x" land inside a character in some lines
  ["A", false, true], ["A", true, true], ["Aア", false, true], ["△", false, true], ["\\\\x", false, true],
  ["\\w+", false, false], ["\\p{Han}+", false, true], ["ａｂｃ", true, true], ["abc", true, true],
  ["[ァ-ン]+", false, true], ["資料|印", false, true], ["ﾃｽﾄ", false, true], ["^表", false, true], ["ト$", false, true],
  ["Aア", false, true, :F], ["△", false, true, :F], ["\\x", false, true, :F], ["ｶﾅ", true, true, :F],
  ["abc", false, true, :W], ["ascii", false, true, :FW], ["表示", false, true, :X],
]
Dir.mktmpdir("are_ja") do |d|
  [["sjis", "Shift_JIS", "sjis"], ["windows-31j", "Windows-31J", "sjis"], ["euc-jp", "EUC-JP", "euc-jp"]].each do |opt, enc, rgenc|
    file = File.join(d, "#{opt}.txt")
    lines = JA_LINES.map { |l| l.encode(enc) }
    File.binwrite(file, lines.map { |l| l.b + "\n" }.join)
    [[], ["--aot-compile", "--run"]].each do |mode|
      JA_CASES.each do |pat, ci, cmp_rg, fixed|
        name = "#{opt} #{mode.join(" ")} #{fixed ? "-F " : ""}/#{pat}/#{ci ? "i" : ""}"
        src = pat.encode(enc)
        src = Regexp.escape(src) if fixed.to_s.include?("F")
        src = "\\b(?:#{src})\\b".encode(enc) if fixed.to_s.include?("W")
        src = "\\A(?:#{src})\\z".encode(enc) if fixed == :X
        re = Regexp.new(src, ci ? Regexp::IGNORECASE : 0)
        want = lines.select { |l| re.match?(l) }.map { |l| l.b + "\n" }.join
        fl = ["-j", "1", "-h", "--encoding=#{opt}", "--color=never", *(ci ? ["-i"] : []), *fixed.to_s.chars.map { "-#{_1 == "W" ? "w" : _1 == "X" ? "x" : _1}" }]
        out, err, st = Open3.capture3(ARE, *mode, *fl, "-e", pat, file, chdir: d)
        if out.b == want.b && st.exitstatus == (want.empty? ? 1 : 0)
          C.ok!(name)
        else
          C.fail!(name, "exit=#{st.exitstatus} got=#{out.b.inspect} want=#{want.b.inspect} #{err}")
        end
        next unless RG && cmp_rg
        rout, = Open3.capture3(RG, "-c", "-E", rgenc, *(ci ? ["-i"] : []), *fixed.to_s.chars.map { "-#{_1 == "W" ? "w" : _1 == "X" ? "x" : _1}" }, "-e", pat, file)
        n = out.b.count("\n")
        rout.to_i == n ? C.ok!("#{name} vs rg") : C.fail!("#{name} vs rg", "are=#{n} rg=#{rout.to_i}")
      end
    end
  end
  # a character the encoding cannot write: exit 2
  _, _, st = Open3.capture3(ARE, "--encoding=euc-jp", "-e", "😀", File.join(d, "euc-jp.txt"))
  st.exitstatus == 2 ? C.ok!("unconvertible pattern exits 2") : C.fail!("unconvertible pattern exits 2", "exit=#{st.exitstatus}")
end

FileUtils.rm_f(corpus_file)
exit(C.report ? 0 : 1)
