# zlib — the Ruby API on top of the C primitives in builtins/zlib.c.
#
# A build without zlib.h leaves those primitives undefined, so requiring this
# file raises LoadError, exactly as a missing extension would.
raise LoadError, "cannot load such file -- zlib" unless respond_to?(:__zlib_version, true)

require "stringio"   # Zlib.gzip / gunzip use it
module Zlib
  __korb_mark_native(self)   # stands in for CRuby's C extension (Refinement#import_methods refuses it)
  ZLIB_VERSION = __zlib_version.freeze
  VERSION      = "3.2.1"

  NO_COMPRESSION      = 0
  BEST_SPEED          = 1
  BEST_COMPRESSION    = 9
  DEFAULT_COMPRESSION = -1

  FILTERED         = 1
  HUFFMAN_ONLY     = 2
  RLE              = 3
  FIXED            = 4
  DEFAULT_STRATEGY = 0

  NO_FLUSH      = 0
  SYNC_FLUSH    = 2
  FULL_FLUSH    = 3
  FINISH        = 4

  BINARY  = 0
  ASCII   = 1
  TEXT    = 1
  UNKNOWN = 2

  MAX_WBITS   = 15
  DEF_MEM_LEVEL = 8
  MAX_MEM_LEVEL = 9
  OS_UNIX = 0x03
  OS_CODE = OS_UNIX

  class Error < StandardError; end
  class StreamEnd < Error; end
  class NeedDict < Error; end
  class DataError < Error; end
  class StreamError < Error; end
  class MemError < Error; end
  class BufError < Error; end
  class VersionError < Error; end
  class InProgressError < Error; end

  module_function

  def zlib_version = ZLIB_VERSION
  # CRuby takes the seed through NUM2ULONG, so anything wider than a machine
  # word is a RangeError rather than a silent truncation.
  SEED_MAX__ = 1 << 64
  SEED_MIN__ = -(1 << 63)
  private_constant :SEED_MAX__, :SEED_MIN__
  def self.__check_seed(v)
    return if v.nil?
    unless v.is_a?(Integer)
      raise TypeError, "no implicit conversion of #{v == true ? 'true' : v == false ? 'false' : v.class} into Integer" unless v.respond_to?(:to_int)
      v = v.to_int
    end
    raise RangeError, "bignum too big to convert into 'unsigned long'" if v >= SEED_MAX__ || v < SEED_MIN__
  end

  # no *args: a checksum loop allocates nothing per call (zip_kit counts)
  def crc32(str = nil, crc = nil) = (Zlib.__check_seed(crc); crc.nil? ? __zlib_crc32(str) : __zlib_crc32(str, crc))
  def adler32(str = nil, crc = nil) = (Zlib.__check_seed(crc); crc.nil? ? __zlib_adler32(str) : __zlib_adler32(str, crc))
  def crc_table = __zlib_crc_table

  def crc32_combine(crc1, crc2, len2) = __zlib_combine(false, crc1.to_int, crc2.to_int, len2.to_int)
  def adler32_combine(a1, a2, len2) = __zlib_combine(true, a1.to_int, a2.to_int, len2.to_int)

  def deflate(str, level = DEFAULT_COMPRESSION) = Deflate.deflate(str, level)
  def inflate(str) = Inflate.inflate(str)

  # With a block, zlib hands the output over in 16 KiB pieces and the call
  # itself answers nil (CRuby's ZSTREAM_AVAIL_OUT_STEP_MAX).
  CHUNK_SIZE = 16384
  def self.__chunked(str, &blk)
    return str unless blk
    i = 0
    while i < str.bytesize
      blk.call(str.byteslice(i, CHUNK_SIZE))
      i += CHUNK_SIZE
    end
    nil
  end

  # A real streaming z_stream lives behind an Integer handle (builtins/zlib.c);
  # #close frees it.  A stream that is never closed leaks its z_stream, which is
  # what a runtime without finalizers can offer.
  class ZStream
    def initialize(deflating, level, window_bits, mem_level = DEF_MEM_LEVEL, strategy = DEFAULT_STRATEGY)
      @mem_level = mem_level
      @strategy = strategy
      begin
        @h = __zstream_open(deflating, level, window_bits, mem_level, strategy)
      rescue ArgumentError
        raise Zlib::StreamError, "stream error"      # deflateInit2 / inflateInit2 refused the parameters (Z_STREAM_ERROR)
      end
      @out = +"".b
      @closed = false
    end

    def __stat = (__zstream_stat(@h) || [0, 0, false, 0, 0])
    private :__stat

    def total_in  = __stat[0]
    def total_out = __stat[1] + @out.bytesize
    def stream_end? = __stat[2]
    alias finished? stream_end?
    def avail_in  = __stat[3]
    def avail_out = 0
    def avail_out=(n); n; end
    def data_type = Zlib::UNKNOWN
    def adler = __stat[4]        # zlib's running checksum of the stream
    def closed? = @closed
    alias ended? closed?
    def flush_next_in = +"".b
    def sync(_str) = false

    def close
      raise Zlib::Error, "stream is not ready" if @closed
      __zstream_close(@h)
      @closed = true
      nil
    end
    alias end close

    def flush_next_out
      @__detached = true
      s = @out
      @out = +"".b
      s
    end

    def reset
      __check_open
      __zstream_close(@h)
      @h = __zstream_open(@deflating, @level || 6, @window_bits, @mem_level, @strategy)
      @out = +"".b
      nil
    end

    private def __check_open
      raise Zlib::Error, "stream is not ready" if @closed
    end

    # Hand the output over in 16 KiB pieces (ZSTREAM_AVAIL_OUT_STEP_MAX).  A
    # short tail is only yielded once the stream has ended; otherwise it stays
    # buffered for the next call, as in CRuby.  `break' out of the block leaves
    # everything not yet yielded in the buffer.
    private def __emit(str, blk)
      return str unless blk
      n = str.bytesize
      i = 0
      lim = stream_end? ? n : n - (n % CHUNK_SIZE)
      begin
        while i < lim
          j = i
          i += CHUNK_SIZE          # count it before yielding: a `break' consumes it
          blk.call(str.byteslice(j, CHUNK_SIZE))
        end
      ensure
        @out = (i < n ? str.byteslice(i, n - i) : +"".b) + @out
      end
      nil
    end

    # Map the C-side error tag onto the Zlib exception the API documents.
    private def __run(str, flush)
      __zstream_run(@h, str, flush)
    rescue RuntimeError => e
      raise Zlib::DataError, (e.message[/error 1: (.+)/, 1] || "data error"), cause: nil if e.message.include?("error 1")   # zlib's own msg, as CRuby
      raise Zlib::NeedDict, "need dictionary", cause: nil if e.message.include?("error 2")
      raise Zlib::BufError, "buffer error", cause: nil
    end
  end

  class Deflate < ZStream
    def self.deflate(str, level = DEFAULT_COMPRESSION, &blk)
      raise Zlib::StreamError, "stream error" if level.is_a?(Integer) && (level < -1 || level > 9)
      Zlib.__chunked(__zlib_deflate(str.to_s.b, level == DEFAULT_COMPRESSION ? 6 : level, MAX_WBITS), &blk)
    end

    def initialize(level = DEFAULT_COMPRESSION, window_bits = MAX_WBITS,
                   mem_level = DEF_MEM_LEVEL, strategy = DEFAULT_STRATEGY)
      # nil is the default (CRuby's ARG_LEVEL / ARG_WBITS / ARG_MEMLEVEL / ARG_STRATEGY; hexapdf passes its nil config)
      level = DEFAULT_COMPRESSION if level.nil?
      window_bits = MAX_WBITS if window_bits.nil?
      mem_level = DEF_MEM_LEVEL if mem_level.nil?
      strategy = DEFAULT_STRATEGY if strategy.nil?
      @deflating = true
      @level = level == DEFAULT_COMPRESSION ? 6 : level
      @window_bits = window_bits
      super(true, @level, window_bits, mem_level, strategy)
    end

    def <<(str)
      __check_open
      @__detached = false
      @out << __run(str.nil? ? nil : str.to_s.b, NO_FLUSH)
      self
    end

    def deflate(str, flush = NO_FLUSH, &blk)
      __check_open
      raise Zlib::StreamError, "stream error" if flush.is_a?(Integer) && (flush < 0 || flush > 5)
      @out << __run(str.nil? ? nil : str.to_s.b, str.nil? ? FINISH : flush)
      __emit(flush_next_out, blk)
    end

    def params(level, strategy)
      __check_open
      @level = level == DEFAULT_COMPRESSION ? 6 : level
      @strategy = strategy
      o = __zstream_params(@h, @level, strategy, @__detached)
      raise Zlib::StreamError, "stream error" if o.nil?
      @out << o
      nil
    end

    # deflateSetDictionary / inflateSetDictionary.  Inflate parks the input it
    # could not consume when it raised NeedDict, so #finish resumes from there.
    def set_dictionary(dict)
      __check_open
      __zstream_set_dict(@h, dict.to_s.b)
      dict
    rescue RuntimeError
      raise Zlib::StreamError, "stream error"
    end

    def finish
      __check_open
      @out << __run(nil, FINISH)
      flush_next_out
    end

    def flush(flush = SYNC_FLUSH)
      __check_open
      @out << __run(nil, flush)
      flush_next_out
    end
  end

  class Inflate < ZStream
    def self.inflate(str, &blk)
      raise TypeError, "no implicit conversion of nil into String" if str.nil?   # StringValue(src); the instance #inflate(nil) is #finish
      raise Zlib::BufError, "buffer error" if str.nil? || str.empty?
      z = new
      begin
        out = z.inflate(str)
        # a stream that never reached its end was truncated
        raise Zlib::BufError, "buffer error" unless z.stream_end?
        Zlib.__chunked(out + z.finish, &blk)
      ensure
        z.close unless z.closed?
      end
    end

    def initialize(window_bits = MAX_WBITS)
      window_bits = MAX_WBITS if window_bits.nil?
      @deflating = false
      @window_bits = window_bits
      @passthrough = +"".b
      super(false, 0, window_bits)
    end

    # Input past the stream's end is passed through to the output, not left
    # pending, so nothing is waiting to be inflated once the stream has ended.
    # (Before the end a leftover is real: NeedDict parks its input here.)
    def avail_in = stream_end? ? 0 : super

    def <<(str)
      __check_open
      if str.nil?
        @out << __run(nil, SYNC_FLUSH)
      elsif stream_end?
        @passthrough << str.to_s.b       # after the end, data passes through
      else
        s = str.to_s.b
        @out << __run(s, NO_FLUSH)
        # the stream may have ended mid-argument: the rest passes through
        n = __stat[3]                    # the raw leftover (avail_in now reports 0 here)
        @passthrough << s.byteslice(s.bytesize - n, n) if n > 0
      end
      self
    end

    def inflate(str, buffer = nil, &blk)
      __check_open
      return finish(&blk) if str.nil?          # inflate(nil) is finish (CRuby)
      unless str.respond_to?(:to_str)
        raise TypeError, "no implicit conversion of #{str == true ? 'true' : str == false ? 'false' : str.class} into String"
      end
      self << str
      return __emit(flush_next_out, blk) if blk
      r = flush_next_out
      buffer ? buffer.replace(r) : r
    end

    def finish(&blk)
      __check_open
      unless stream_end?
        @out << __run(nil, SYNC_FLUSH)
        raise Zlib::BufError, "buffer error" unless stream_end?
      end
      r = flush_next_out + @passthrough
      @passthrough = +"".b
      __emit(r, blk)
    end

    # deflateSetDictionary / inflateSetDictionary.  Inflate parks the input it
    # could not consume when it raised NeedDict, so #finish resumes from there.
    def set_dictionary(dict)
      __check_open
      __zstream_set_dict(@h, dict.to_s.b)
      dict
    rescue RuntimeError
      raise Zlib::StreamError, "stream error"
    end
    def sync_point? = false
  end

  # ---- gzip ----------------------------------------------------------------

  class GzipFile
    class Error < Zlib::Error
      attr_reader :input, :inflate
    end
    class CRCError < Error; end
    class LengthError < Error; end
    class NoFooter < Error; end

    OS_CODE = Zlib::OS_CODE

    attr_writer :comment, :orig_name
    attr_accessor :level, :sync
    attr_reader :mtime
    attr_reader :crc, :os_code

    # The header fields live in the stream, so CRuby refuses to read them back
    # once it is closed.
    def comment;   __check_closed; @comment;   end
    def orig_name; __check_closed; @orig_name; end
    private def __check_closed
      raise Zlib::GzipFile::Error, "closed gzip stream" if @closed
    end

    def initialize
      @closed = false
      @os_code = OS_CODE
      @crc = 0
      @sync = false
    end

    def closed? = @closed
    def finish = close
    def to_io = @io
    def path
      raise NoMethodError, "undefined method 'path'" unless @io.respond_to?(:path)
      @io.path
    end

    def self.wrap(*args, **kw)
      obj = new(*args, **kw)
      return obj unless block_given?
      begin
        yield obj
      ensure
        obj.close unless obj.closed?
      end
    end
  end

  class GzipWriter < GzipFile
    def self.open(filename, level = nil, strategy = nil, **opts, &blk)
      io = File.open(filename, "wb")
      w = new(io, level, strategy)
      return w unless blk
      begin
        blk.call(w)
      ensure
        w.close unless w.closed?
      end
    end

    def initialize(io, level = nil, strategy = nil, **opts)
      super()
      @io = io
      @level = level.nil? || level == DEFAULT_COMPRESSION ? 6 : level
      @deflate = Zlib::Deflate.new(@level, -MAX_WBITS)     # raw deflate: we write the gzip wrapper
      @crc = 0
      @size = 0
      @pending = +"".b
      @mtime = nil
    end

    # The gzip header carries mtime/orig_name/comment, so they can only be set
    # before anything is written (CRuby writes the header on the first write).
    def mtime=(t)
      __check_header
      @mtime = t.is_a?(Integer) ? Time.at(t) : t
    end
    def orig_name=(n)
      __check_header
      @orig_name = n.to_s
    end
    def comment=(n)
      __check_header
      @comment = n.to_s
    end
    # CRuby emits the header on the first #write, even a zero-length one.
    private def __check_header
      __check_closed
      raise Zlib::GzipFile::Error, "header is already written" if @header_written
    end

    def write(*args)
      __check_closed
      @header_written = true
      n = 0
      args.each do |a|
        s = a.to_s.b
        @crc = Zlib.crc32(s, @crc)
        @size += s.bytesize
        @pending << @deflate.deflate(s, NO_FLUSH)   # the data is in zlib before the header goes out
        __emit
        n += s.bytesize
      end
      n
    end
    def <<(s) = (write(s); self)
    def print(*args) = (args.each { |a| write(a) }; nil)
    def printf(fmt, *args) = (write(format(fmt, *args)); nil)
    def putc(ch) = (write(ch.is_a?(Integer) ? (ch & 0xff).chr : ch.to_s[0]); ch)
    def puts(*args)
      return write("\n") && nil if args.empty?
      args.flatten.each { |a| s = a.to_s; write(s); write("\n") unless s.end_with?("\n") }
      nil
    end
    def pos = (raise Zlib::GzipFile::Error, "closed gzip stream" if @closed; @size)
    alias tell pos
    # the compressed data so far reaches the IO (CRuby: Z_SYNC_FLUSH by default)
    def flush(flush = SYNC_FLUSH)
      __check_closed
      @pending << @deflate.flush(flush) unless flush == NO_FLUSH
      __emit
      @io.flush if @io.respond_to?(:flush)
      self
    end

    # ends the stream (the rest and the trailer in one write) and returns the IO without closing it
    # a second finish is an error; close after finish / close is a no-op (nil) and leaves the IO alone (CRuby)
    def finish
      raise Zlib::GzipFile::Error, "closed gzip stream" if @closed
      @closed = true
      @pending << @deflate.finish << [@crc, @size & 0xffffffff].pack("VV")
      @deflate.close
      __emit
      @io
    end

    def close
      return nil if @closed
      io = finish
      io.close if io.respond_to?(:close)
      io
    end

    # the header goes out on the first write, then whatever output is pending;
    # a raising IO leaves the data in zlib / the pending buffer, not lost (CRuby)
    private def __emit
      unless @header_out
        @header_out = true
        @io.write(__gzip_header)
      end
      return if @pending.empty?
      out = @pending
      @pending = +"".b
      @io.write(out)
    end

    private def __gzip_header
      flg = 0
      flg |= 0x08 if @orig_name
      flg |= 0x10 if @comment
      xfl = @level == BEST_COMPRESSION ? 2 : (@level == BEST_SPEED ? 4 : 0)
      h = [0x1f, 0x8b, 8, flg, (@mtime ? @mtime.to_i : Time.now.to_i), xfl, @os_code].pack("CCCCVCC")
      h << @orig_name.b << "\0" if @orig_name
      h << @comment.b << "\0" if @comment
      h
    end
  end

  class GzipReader < GzipFile
    include Enumerable

    def self.open(filename, **opts, &blk)
      io = File.open(filename, "rb")
      r = begin
            new(io, **opts)
          rescue StandardError
            io.close
            raise
          end
      return r unless blk
      begin
        blk.call(r)
      ensure
        r.close unless r.closed?
      end
    end

    def self.zcat(io, **opts, &blk)
      out = +"".b                                  # CRuby's buffer is binary whatever the members' encoding
      loop do
        r = new(io, **opts)
        s = r.read
        blk ? blk.call(s) : out << s.b
        u = r.unused or break
        io = StringIO.new(u)
      end
      blk ? nil : out
    end

    def initialize(io, **opts)
      super()
      @io = io
      @raw = +"".b                 # the compressed bytes read so far
      @src_eof = false
      @use_read = false
      @data = +"".b                # what was inflated so far; @pos is the reader's place in it
      @pos = 0
      @pos_bias = 0
      @lineno = 0
      @crc = 0
      @z_end = false
      ext, int = opts[:external_encoding], opts[:internal_encoding]
      if (e = opts[:encoding])
        e, i = e.to_str.split(":", 2) if e.respond_to?(:to_str)
        ext ||= e
        int ||= i
      end
      @ext_enc = ext && (ext.is_a?(Encoding) ? ext : Encoding.find(ext))
      @int_enc = int && (int.is_a?(Encoding) ? int : Encoding.find(int))
      @int_enc = nil if @int_enc == (@ext_enc || Encoding.default_external)   # no conversion to itself
      __read_header
      @inflater = Zlib::Inflate.new(-MAX_WBITS)
    end

    def read(len = nil, outbuf = nil)
      __check
      if len.nil?
        __fill_all
      else
        __fill_upto(@pos + len)
      end
      if len.nil?
        __at_end if @pos >= @data.bytesize
        s = @data.byteslice(@pos..) || +"".b
        @pos = @data.bytesize
        s = __newstr(s)
      else
        raise ArgumentError, "negative length #{len} given" if len < 0
        return outbuf ? outbuf.replace(+"".b) : +"".b if len == 0
        (__at_end; return nil) if @pos >= @data.bytesize
        s = @data.byteslice(@pos, len) || +"".b
        @pos += s.bytesize
      end
      outbuf ? outbuf.replace(s) : s
    end

    def readpartial(len, outbuf = nil)
      __fill_upto(@pos + 1)
      __at_end if @pos >= @data.bytesize && len > 0
      raise EOFError, "end of file reached" if @pos >= @data.bytesize && len > 0
      read(len, outbuf)
    end

    # gzreader_gets's rb_scan_args("11") + NUM2LEN: a lone argument that is no String is the limit
    private def __gets_args(args)
      raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 1..2)" if args.size > 2
      return [$/, nil] if args.empty?
      rs, lim = args
      if !lim.nil?
        rs = __to_str(rs) unless rs.nil?
      elsif !rs.nil?
        if (tmp = __check_str(rs)).nil?
          lim = rs
          rs = $/
        else
          rs = tmp
        end
      end
      [rs, lim.nil? ? nil : __to_len(lim)]
    end
    private def __check_str(v) = v.is_a?(String) ? v : (v.respond_to?(:to_str) ? v.to_str : nil)
    private def __to_str(v)
      r = __check_str(v)
      raise TypeError, "no implicit conversion of #{__tname(v)} into String" if r.nil?
      r
    end
    private def __to_len(v)
      return v if v.is_a?(Integer)
      return v.to_int if v.respond_to?(:to_int)
      raise TypeError, "no implicit conversion of #{__tname(v)} into Integer"
    end
    private def __tname(v) = v.nil? ? "nil" : (v == true ? "true" : (v == false ? "false" : v.class))
    # each_line / readlines refuse a zero limit (gzreader_check_limit)
    private def __check_limit(args, name)
      return if args.empty?
      raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 1..2)" if args.size > 2
      rs, lim = args
      lim = rs if lim.nil? && !rs.nil? && __check_str(rs).nil?
      raise ArgumentError, "invalid limit: 0 for #{name}" if !lim.nil? && __to_len(lim) == 0
    end

    def gets(*args)
      line = __gets(args)
      $_ = line if line
      line
    end

    private def __gets(args)
      __check
      sep, limit = __gets_args(args)
      limit = nil if limit && limit < 0
      return +"".b if limit == 0
      if sep.nil?
        if limit.nil?
          __fill_all
        else
          __fill_upto(@pos + limit + 8)
        end
        avail = @data.bytesize - @pos
        (__at_end; return nil) if avail <= 0
        n = limit.nil? || avail <= limit ? avail : __char_end(limit)
        return __take(n, false)
      end
      para = sep.empty?                                  # paragraph mode: skip blank lines, stop at "\n\n"
      sb = para ? "\n\n".b : sep.b
      if para
        __fill_all
        @pos += 1 while @pos < @data.bytesize && @data.getbyte(@pos) == 10
      else
        __fill_step until @z_end || @data.index(sb, @pos) || (limit && @data.bytesize - @pos >= limit + 8)
      end
      avail = @data.bytesize - @pos
      (__at_end; return nil) if avail <= 0
      i = @data.index(sb, @pos)
      if i && (limit.nil? || i - @pos + sb.bytesize <= limit)
        n = i - @pos + sb.bytesize
      elsif limit.nil? || avail <= limit
        n = avail
      else
        n = __char_end(limit)                            # cut at the limit, then on to the end of that character
      end
      __take(n, para)
    end

    # n bytes from @pos extended to the end of the character the last of them is in
    private def __char_end(n)
      acc = 0
      @data.byteslice(@pos, n + 8).force_encoding(__enc).each_char { |ch| acc += ch.bytesize; break if acc >= n }
      acc < n ? n : acc
    end
    private def __take(n, para)
      b = @data.byteslice(@pos, n)
      @pos += n
      @lineno += 1
      @pos += 1 while para && @pos < @data.bytesize && @data.getbyte(@pos) == 10   # the run of newlines after the paragraph
      __newstr(b)
    end
    private def __newstr(b) = @int_enc ? b.dup.force_encoding(external_encoding).encode(@int_enc) : b.dup.force_encoding(__enc)

    def readline(*args) = (gets(*args) or raise EOFError, "end of file reached")
    def each(*args, &blk)
      return to_enum(:each, *args) unless blk
      __check_limit(args, "each_line")
      while (l = __gets(args)); blk.call(l); end
      self
    end
    alias each_line each
    def readlines(*args)
      __check_limit(args, "readlines")
      a = []
      while (l = __gets(args)); a << l; end
      a
    end
    def lines(*args) = readlines(*args)

    def getc
      __check
      __fill_upto(@pos + 4)
      (__at_end; return nil) if @pos >= @data.bytesize
      c = @data.byteslice(@pos, 4).to_s.force_encoding(__enc)[0]
      @pos += c.bytesize
      c
    end
    def readchar = (getc or raise EOFError, "end of file reached")
    def getbyte
      __fill_upto(@pos + 1)
      (__at_end; return nil) if @pos >= @data.bytesize
      b = @data.getbyte(@pos); @pos += 1; b
    end
    def readbyte = (getbyte or raise EOFError, "end of file reached")
    def each_char(&blk) = (return to_enum(:each_char) unless blk; while (c = getc); blk.call(c); end; self)
    def each_byte(&blk) = (return to_enum(:each_byte) unless blk; while (b = getbyte); blk.call(b); end; self)
    # CRuby splices the character back into the stream (it need not be the one
    # that was read), so rebuild the buffer rather than just moving the cursor.
    def ungetc(c)
      s = c.is_a?(Integer) ? c.chr(__enc) : c.to_s
      __unget(s.b)
    end

    def ungetbyte(b)
      s = b.is_a?(Integer) ? (b & 0xff).chr : b.to_s
      __unget(s.b)
    end

    # #pos goes NEGATIVE when more is pushed back than was read (CRuby counts
    # the pushback against the original stream position), so track the shift.
    private def __unget(bytes)
      @data = @data.byteslice(0, @pos).to_s + bytes + @data.byteslice(@pos..).to_s
      @pos_bias -= bytes.bytesize
      nil
    end

    def eof? = (__fill_upto(@pos + 1); @pos >= @data.bytesize)
    alias eof eof?
    def pos = @pos + @pos_bias
    alias tell pos
    def lineno = @lineno
    def lineno=(n); @lineno = n; end
    def rewind
      __fill_all                                       # the source is read through before it moves
      @io.seek(0, IO::SEEK_SET) if @io.respond_to?(:seek)   # CRuby rewinds the source io
      @pos = 0
      @pos_bias = 0
      @lineno = 0
      0
    end
    def unused = (@z_end && @pos >= @data.bytesize ? (__at_end; @unused) : nil)   # what follows this member, once it is read through
    def external_encoding = @ext_enc || Encoding.default_external

    def close
      return nil if @closed
      @closed = true
      @io.close if @io.respond_to?(:close)
      raise(*@footer_err) if @z_end && @footer_err && @pos >= @data.bytesize
      @io
    end

    def finish                                         # ends the gzip stream, leaves the IO open
      raise Zlib::GzipFile::Error, "closed gzip stream" if @closed
      @closed = true
      raise(*@footer_err) if @z_end && @footer_err && @pos >= @data.bytesize
      @io
    end

    private def __enc = @int_enc || @ext_enc || Encoding.default_external
    private def __check
      raise Zlib::GzipFile::Error, "closed gzip stream" if @closed
    end

    # gzfile_read_raw: 2 KB of the source by #readpartial, else #read; false at its end
    private def __raw_more
      return false if @src_eof
      chunk = begin
                @use_read ? @io.read(2048) : @io.readpartial(2048)
              rescue NoMethodError
                raise if @use_read
                @use_read = true
                retry
              rescue EOFError
                nil
              end
      if chunk.nil? || chunk.empty?
        @src_eof = true
        return false
      end
      @raw << chunk.b
      true
    end
    private def __raw_need(n)
      while @raw.bytesize < n
        return false unless __raw_more
      end
      true
    end
    private def __raw_upto_nul(i)
      until (j = @raw.index("\0".b, i))
        raise Zlib::GzipFile::Error, "not in gzip format" unless __raw_more
      end
      j
    end

    # The gzip wrapper up to the deflate body (@fed: the body's first byte)
    private def __read_header
      raise Zlib::GzipFile::Error, "not in gzip format" unless __raw_need(10)
      raise Zlib::GzipFile::Error, "not in gzip format" unless @raw.getbyte(0) == 0x1f && @raw.getbyte(1) == 0x8b
      raise Zlib::GzipFile::Error, "unsupported compression method #{@raw.getbyte(2)}" unless @raw.getbyte(2) == 8
      flg = @raw.getbyte(3)
      @mtime = Time.at(@raw.byteslice(4, 4).unpack1("V"))
      @level = @raw.getbyte(8) == 2 ? BEST_COMPRESSION : (@raw.getbyte(8) == 4 ? BEST_SPEED : DEFAULT_COMPRESSION)
      @os_code = @raw.getbyte(9)
      i = 10
      if (flg & 0x04) != 0                                  # FEXTRA
        raise Zlib::GzipFile::Error, "not in gzip format" unless __raw_need(i + 2)
        xlen = @raw.byteslice(i, 2).unpack1("v"); i += 2 + xlen
        raise Zlib::GzipFile::Error, "not in gzip format" unless __raw_need(i)
      end
      if (flg & 0x08) != 0                                  # FNAME
        j = __raw_upto_nul(i); @orig_name = @raw.byteslice(i, j - i); i = j + 1
      end
      if (flg & 0x10) != 0                                  # FCOMMENT
        j = __raw_upto_nul(i); @comment = @raw.byteslice(i, j - i); i = j + 1
      end
      if (flg & 0x02) != 0                                  # FHCRC
        raise Zlib::GzipFile::Error, "not in gzip format" unless __raw_need(i + 2)
        i += 2
      end
      @fed = i
    end

    # Inflate what the source has next; at the deflate stream's end check the footer (CRC + ISIZE)
    private def __fill_step
      return if @z_end
      raise Zlib::GzipFile::Error, "unexpected end of file" if @fed >= @raw.bytesize && !__raw_more
      before = @inflater.total_in
      out = begin
              @inflater.inflate(@raw.byteslice(@fed, @raw.bytesize - @fed))
            rescue Zlib::Error
              raise Zlib::GzipFile::Error, "invalid compressed data"
            end
      @crc = Zlib.crc32(out, @crc)
      @data << out
      unless @inflater.stream_end?
        @fed = @raw.bytesize
        return
      end
      foot = @fed + (@inflater.total_in - before)
      @inflater.close
      @z_end = true
      unless __raw_need(foot + 8)
        @footer_err = [Zlib::GzipFile::NoFooter, "footer is not found"]
        return
      end
      want_crc, want_len = @raw.byteslice(foot, 8).unpack("VV")
      @unused = foot + 8 < @raw.bytesize ? @raw.byteslice(foot + 8, @raw.bytesize - foot - 8) : nil
      @footer_err = if want_len != (@data.bytesize & 0xffffffff) then [Zlib::GzipFile::LengthError, "invalid compressed data -- length error"]
                    elsif want_crc != @crc then [Zlib::GzipFile::CRCError, "invalid compressed data -- crc error"]
                    end
    end
    # a read that finds nothing left: the footer's verdict (gzfile_check_footer)
    private def __at_end
      __fill_all
      raise(*@footer_err) if @footer_err
    end
    private def __fill_upto(n) = (__fill_step while !@z_end && @data.bytesize < n)
    private def __fill_all = (__fill_step until @z_end)
  end

  def gzip(str, level: nil, strategy: nil)
    io = StringIO.new(+"".b)
    w = GzipWriter.new(io, level, strategy)
    w.write(str)
    w.close
    io.string
  end

  def gunzip(str)
    s = str.b
    raise GzipFile::Error, "unexpected end of string" if s.bytesize < 10   # CRuby zlib_gunzip checks the sizes of the String itself
    r = GzipReader.new(StringIO.new(s))
    out = r.read.force_encoding(Encoding::BINARY)                            # zlib_gunzip returns raw bytes (GzipReader#read would tag the external encoding)
    fe = r.instance_variable_get(:@footer_err)                             # the trailer: a short one ends the String, a wrong one is its own error
    raise GzipFile::Error, "unexpected end of string" if fe && fe[0] == GzipFile::NoFooter
    raise(*fe) if fe
    out
  end
  module_function :gzip, :gunzip
end
