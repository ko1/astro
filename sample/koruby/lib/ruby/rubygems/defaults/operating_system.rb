# frozen_string_literal: true
# koruby's rubygems defaults (the packager hook rubygems.rb loads after its own
# defaults).  koruby runs CRuby's rubygems unchanged; only the places where koruby
# is not CRuby are adjusted here.

module Gem
  # replaced below; removed first so `ruby -W` does not report the redefinitions
  class << self
    remove_method :default_bindir, :user_dir, :operating_system_defaults
  end

  # Executables go to the install root's bin/, not beside the koruby binary
  # (RbConfig bindir is the running binary's directory).  A bindir someone set
  # afterwards (rubygems' own tests do) is followed, as CRuby does.
  KORB_EXE_BINDIR = RbConfig::CONFIG["bindir"].dup.freeze
  private_constant :KORB_EXE_BINDIR
  def self.default_bindir
    b = RbConfig::CONFIG["bindir"]
    b == KORB_EXE_BINDIR ? File.join(RbConfig::CONFIG["prefix"], "bin") : b
  end

  # Gems a user installs with koruby stay apart from CRuby's (~/.gem/ruby/...):
  # koruby builds C extensions as .kompat.so (or leaves them out), so the two installs differ.
  def self.user_dir
    File.join(Gem.user_home, ".gem", "koruby", RbConfig::CONFIG["ruby_version"])
  end

  # rdoc (ri generation) requires rbs, whose C extension koruby cannot load
  def self.operating_system_defaults
    { "gem" => "--no-document" }
  end

  # C extensions are built with mkmf as foo.kompat.so, for koruby's compatibility
  # layer (the .so CRuby builds is never loaded).  One that does not build is left
  # out instead of failing the install: the gem's pure-Ruby parts work, koruby's own
  # lib/ stands in where it has one, and a `require` of the rest is a LoadError.
  # The build-complete marker is still written: rubygems and bundler would otherwise
  # ignore the gem as one whose extensions are missing.
  module KorubyExtensionFallback
    # extensions that build but misbehave on koruby (docs/todo.md): left out on purpose
    KNOWN_BAD = {
      "date" => "Date.parse reads captures after mutating the matched string; koruby's MatchData follows the mutation",
    }.freeze

    def build_extensions
      return if @spec.extensions.empty?
      return korb_leave_out(KNOWN_BAD[@spec.name]) if KNOWN_BAD.key?(@spec.name)
      super
    rescue Gem::Ext::BuildError, Gem::InstallError => e
      korb_leave_out("did not build for koruby: #{e.message.lines.first&.chomp}")
    end

    private def korb_leave_out(reason)
      warn "koruby: left out the C extensions of #{@spec.full_name} (#{reason}); koruby's own lib/ stands in where it has one"
      # all or nothing: an extension that did build next to one that did not (json: generator yes,
      # parser no) would load against koruby's own half
      [@spec.full_gem_path, @spec.extension_dir].each do |dir|
        Dir.glob(File.join(dir, "**", "*.kompat.so")).each { |f| File.delete(f) }
      end
      marker = @spec.gem_build_complete_path
      FileUtils.mkdir_p File.dirname(marker)
      FileUtils.touch marker
    end
  end

  pre_install do |_installer|
    Gem::Ext::Builder.prepend(KorubyExtensionFallback) unless Gem::Ext::Builder < KorubyExtensionFallback
    true
  end

  # The default gems' specs (specifications/default, ~44 gemspecs) are loaded and registered on the
  # first `require` / lookup that names one of their files, not at boot.  tools/make_gem_table.rb (make root)
  # reads the gemspecs statically into a table; a table that does not match the files on disk is ignored
  # and Specification.load_defaults runs as upstream.  KORUBY_GEM_LAZY=0 turns this off.
  module KorubyLazyDefaults
    @t = @started = nil

    def self.table
      blob = File.binread(File.join(Gem.default_dir, "koruby_default_spec_table"))
      kpos = blob.index("\nK\t") or return
      head = blob.byteslice(0, kpos).split("\n")
      hd, fmt, ver, dir, dsec, dnsec, bsize, bsec, bnsec, sfx = head[1].split("\t")
      return unless hd == "H" && (fmt == "1" && ver == Gem::VERSION && sfx == Gem.suffixes.join(",") && dir == File.expand_path(Gem.default_specifications_dir))
      return unless same?(dir, dsec, dnsec) && same?(RbConfig.ruby, bsec, bnsec, bsize)
      specs = head.drop(2).map { _1.split("\t") }
      return unless specs.all? { |_, name, size, sec, nsec| same?(File.join(dir, name), sec, nsec, size) }
      { blob: blob, dir: dir, specs: specs, done: [], busy: [] }
    rescue StandardError
      nil
    end

    def self.same?(path, sec, nsec, size = nil)
      st = File.stat(path)
      st.mtime.tv_sec == sec.to_i && st.mtime.tv_nsec == nsec.to_i && (size.nil? || st.size == size.to_i)
    end

    # the spec for gemspec i, loaded and its keys registered.  done is set only after the load
    # succeeds (an exception or Timeout retries later); busy stops one thread re-entering.  Another
    # thread loading the same gem is harmless: Specification.load caches one object under its own mutex.
    def self.realize(i)
      t = @t or return
      return if t[:done][i] || t[:busy][i].equal?(Thread.current)
      t[:busy][i] = Thread.current
      begin
        spec = Gem::Specification.load(File.join(t[:dir], t[:specs][i][1]))
        if spec
          map = Gem.instance_variable_get(:@path_to_default_spec_map)
          blob = t[:blob]
          s = blob.index("\nG\t#{i}\t") + 1
          blob.byteslice(s, blob.index("\n", s) - s).split("\t").drop(2).each { map[_1] = spec }
        end
        t[:done][i] = true
      ensure
        t[:busy][i] = nil
      end
      @t = nil if t[:done].count(true) == t[:specs].size
      spec
    end

    # gemspec number of a require name, or nil.  The K lines become a Hash on the first call
    # (not at boot: boot only needs scan_lookup for $LOADED_FEATURES entries under a load path).
    def self.lookup(path)
      return unless (t = @t) && path.is_a?(String)
      h = t[:index] ||= begin
        blob = t[:blob]
        k = blob.index("\nK\t")
        h = {}
        blob.byteslice(k + 1, blob.index("\nG\t", k) - k).each_line { |l| _, key, i = l.split("\t"); h[key] = i.to_i }
        h
      end
      h[path]
    end

    def self.scan_lookup(path)
      return unless (t = @t) && path.is_a?(String) && !path.include?("\t") && !path.include?("\n")
      blob = t[:blob]
      s = blob.index("\nK\t#{path}\t") or return
      s += path.bytesize + 4
      blob.byteslice(s, blob.index("\n", s) - s).to_i
    end

    def self.realize_key(path)
      i = lookup(path) and realize(i)
    end

    def self.realize_all
      @t&.then { |t| t[:specs].size.times { realize(_1) } }
    end

    def self.start
      return stop && false if @started   # only the first call at boot is lazy
      @started = true
      return unless (@t = table)
      # files that loading every gemspec pulls in: keep $LOADED_FEATURES and the autoload state as upstream's
      [Gem::Util, Gem::ContentAddress, Gem::Dependency]
      # register_default_spec activates a spec whose file is already in $LOADED_FEATURES
      lps = Gem.send(:default_gem_load_paths)
      act = []
      $LOADED_FEATURES.each do |f|
        lps.each do |lp|
          next unless f.start_with?(lp) && f.getbyte(lp.bytesize) == 47
          i = scan_lookup(f.byteslice(lp.bytesize + 1, f.bytesize)) and act << i
        end
      end
      act.uniq.sort.each { |i| realize(i)&.activate }
      true
    end

    def self.stop
      realize_all
      @t = nil
      true
    end

    module Gem_
      def find_default_spec(path) = (KorubyLazyDefaults.realize_key(path); super)
      def find_unresolved_default_spec(path) = (KorubyLazyDefaults.realize_key(path); super)
      def register_default_spec(spec) = (KorubyLazyDefaults.stop; super)
      def clear_default_specs = (KorubyLazyDefaults.stop; super)
    end

    module Specification_
      def load_defaults = (KorubyLazyDefaults.start ? nil : super)
    end
  end

  unless ENV["KORUBY_GEM_LAZY"] == "0"
    Gem.singleton_class.prepend(KorubyLazyDefaults::Gem_)
    Gem::Specification.singleton_class.prepend(KorubyLazyDefaults::Specification_)
  end

  # CRuby's gem_prelude requires bundled_gems at boot; koruby loads it on first use
  # (cgi.rb: `warn ..., uplevel: Gem::BUNDLED_GEMS.uplevel if $VERBOSE`)
  autoload :BUNDLED_GEMS, "bundled_gems"
end
