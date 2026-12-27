# frozen_string_literal: true
# Gem.default_dir の specifications/default の gemspec を prism で静的に読み（eval しない）、
# Gem.register_default_spec が作る「require 名 -> gemspec」の表を OUT に Marshal で書く。
# 読めない gemspec が 1 本でもあるか、鍵が gem をまたいで重なるときは、表を書かず非 0 で終わる（起動は今の道）。
# 使い方: koruby tools/make_gem_table.rb OUT   (koruby の rubygems を使うので koruby で走らせる)
require "prism"

out = ARGV.fetch(0)
dir = Gem.default_specifications_dir
base = File.expand_path(dir)
paths = Gem::Util.glob_files_in_dir("*.gemspec", dir)

ATTRS = %i[files test_files executables bindir extra_rdoc_files extensions require_paths].freeze
SETTERS = ATTRS.map { :"#{_1}=" }.freeze

def lit(node)
  case node
  when Prism::StringNode then node.unescaped
  when Prism::CallNode
    node.name == :freeze && node.arguments.nil? && node.block.nil? && node.receiver.is_a?(Prism::StringNode) ? node.receiver.unescaped : nil
  end
end

def lit_array(node)
  return nil unless node.is_a?(Prism::ArrayNode)
  a = node.elements.map { lit(_1) }
  a.all? ? a : nil
end

def each_node(node, &blk)
  blk.call(node)
  node.compact_child_nodes.each { each_node(_1, &blk) }
end

# gemspec 1 本の {files:, require_paths:} か、読めなければ [nil, 理由]
def read_gemspec(path)
  prog = Prism.parse_file(path)
  return [nil, "parse error"] unless prog.success?
  body = prog.value.statements.body
  return [nil, "not a single Gem::Specification.new"] unless body.size == 1
  call = body[0]
  return [nil, "no block"] unless call.is_a?(Prism::CallNode) && call.name == :new && call.block.is_a?(Prism::BlockNode)
  params = call.block.parameters&.parameters&.requireds
  return [nil, "block param"] unless params&.size == 1
  var = params[0].name
  top = call.block.body.is_a?(Prism::StatementsNode) ? call.block.body.body : []
  vals = {}
  allowed = {}.compare_by_identity
  top.each do |st|
    next unless st.is_a?(Prism::CallNode) && st.receiver.is_a?(Prism::LocalVariableReadNode) && st.receiver.name == var
    next unless SETTERS.include?(st.name)
    arg = st.arguments&.arguments
    return [nil, "#{st.name} arity"] unless arg&.size == 1
    v = st.name == :bindir= ? lit(arg[0]) : lit_array(arg[0])
    return [nil, "#{st.name} not literal"] if v.nil?
    vals[st.name.to_s.chomp("=").to_sym] = v
    allowed[st] = true
  end
  # 上の代入以外で、files 系を触る文があれば読めない（+= や << や if の中）
  bad = nil
  each_node(call.block.body) do |n|
    next unless n.is_a?(Prism::CallNode) && n.receiver.is_a?(Prism::LocalVariableReadNode) && n.receiver.name == var
    bad ||= n.name if (ATTRS.include?(n.name) || SETTERS.include?(n.name)) && !allowed[n]
  end
  return [nil, "other use of #{bad}"] if bad
  # 使われ方が rubygems と違う書き方（s を別の変数に渡す等）は拾えないので、s が引数になる式も拒否する
  each_node(call.block.body) do |n|
    next unless n.is_a?(Prism::CallNode) && n.arguments
    bad ||= :arg if n.arguments.arguments.any? { _1.is_a?(Prism::LocalVariableReadNode) && _1.name == var }
  end
  return [nil, "spec passed as argument"] if bad
  return [nil, "no files"] unless vals[:files] && vals[:require_paths]
  [vals, nil]
end

specs = []
tables = []
paths.each do |path|
  vals, why = read_gemspec(path)
  unless vals
    warn "make_gem_table: #{File.basename(path)}: #{why}"
    exit 1
  end
  st = File.stat(path)
  specs << [File.basename(path), st.size, st.mtime.tv_sec, st.mtime.tv_nsec]
  bindir = vals[:bindir] || "bin"
  execs = vals[:executables]&.map { File.join(bindir, _1) }
  files = [vals[:files], vals[:test_files], execs, vals[:extra_rdoc_files], vals[:extensions]].flatten.compact.uniq.sort
  tables << [vals[:require_paths], files]
end

native = Gem.dynamic_library_suffixes.reject(&:empty?)
sre = Gem.suffix_regexp
keys = {}
tables.each_with_index do |(rps, files), i|
  prefixes = rps.map { _1 + "/" }
  new_format = prefixes.any? { |p| files.any? { _1.start_with?(p) } }
  prefix_pattern = /^(#{prefixes.join("|")})/ if new_format
  files.each do |file|
    if new_format
      file = file.sub(prefix_pattern, "")
      unless $~
        next if file.include?("/")
        next unless file.end_with?(*native)
      end
    end
    next if file.start_with?("rubygems/")
    stripped = file.sub(sre, "")
    [file, stripped].each do |k|
      if keys.key?(k) && keys[k] != i
        warn "make_gem_table: key #{k.inspect} in #{specs[keys[k]][0]} and #{specs[i][0]}"
        exit 1
      end
      keys[k] = i
    end
    # 実行時は「$LOADED_FEATURES の項目 - load path」を鍵として引く。拡張子を持つ鍵が stripped 側から出るのは拒否
    if stripped != file && stripped.sub(sre, "") != stripped
      warn "make_gem_table: stripped key #{stripped.inspect} still has a suffix"
      exit 1
    end
  end
end

dst = File.stat(base)
bin = File.stat(RbConfig.ruby)
# 行の形式（起動時に Marshal.load せず、鍵は String#index で引く）:
#   H fmt gem_version dir dir_mtime(sec nsec) bin(size sec nsec) suffixes(,区切り)
#   S name size sec nsec          gemspec（glob の順）
#   K key i                       require 名 -> gemspec の番号
#   G i key key ...               gemspec ごとの鍵（実体にするとき map に入れる分）
fields = [keys.keys, specs.flatten, base, Gem::VERSION, Gem.suffixes].flatten
if fields.any? { _1.to_s.match?(/[\t\n]/) }
  warn "make_gem_table: a tab or newline in a name"
  exit 1
end
lines = ["H", 1, Gem::VERSION, base, dst.mtime.tv_sec, dst.mtime.tv_nsec, bin.size, bin.mtime.tv_sec, bin.mtime.tv_nsec, Gem.suffixes.join(",")].join("\t") + "\n"
specs.each { |name, size, sec, nsec| lines << "S\t#{name}\t#{size}\t#{sec}\t#{nsec}\n" }
keys.each { |k, i| lines << "K\t#{k}\t#{i}\n" }
specs.size.times { |i| lines << "G\t#{i}\t#{keys.select { |_, j| j == i }.keys.join("\t")}\n" }
File.binwrite(out + ".tmp", "\n" + lines)
File.rename(out + ".tmp", out)
puts "make_gem_table: gemspecs=#{specs.size} keys=#{keys.size} -> #{out}"
