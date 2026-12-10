# IO::Buffer — byte-buffer emulation on top of a binary backing String.
# Ruby 4.1: IO::Buffer::Storage holds the bytes (Buffer.new / .for / .map make one); IO::Buffer::Slice is a view
# relative to its immediate parent (@parent, @rel, @size), so it survives the parent being resized or relocated.
# A slice resolves its bytes at each access by walking up to its Storage (__resolve); every view on the way must
# fit its parent's current range, or the slice is invalid until it fits again.
# CRuby の IO::Buffer は malloc/mmap 領域だが、koruby では共有参照される
# String (@source) + オフセットで表現する:
#   - .for(string) / #slice は同じ String オブジェクトを参照するので
#     write-through が成立する (bytesplice/setbyte は in-place 変更)。
#   - free/transfer は @source を手放して NULL 状態にする。generation
#     (@gen) を bump し、slice 側は親の @gen スナップショットと照合して
#     valid? を答える (親メモリが解放された slice は invalid)。
#   - mmap 系 (.map) はファイル内容のコピーで代用する (flush はしない)。
class IO
  class Buffer
    include Comparable

    class AccessError < RuntimeError; end
    class LockedError < RuntimeError; end
    class AllocationError < RuntimeError; end
    class InvalidatedError < RuntimeError; end
    class MaskError < ArgumentError; end

    EXTERNAL = 1
    INTERNAL = 2
    MAPPED   = 4
    SHARED   = 8
    LOCKED   = 32
    PRIVATE  = 64
    READONLY = 128

    PAGE_SIZE    = 4096
    # mmap の offset に要求される整列単位 (CRuby では実行時のページサイズ)
    MAP_ALIGNMENT = 4096
    DEFAULT_SIZE = 65536

    # type → [byte size, pack format]  (大文字 = big-endian / network order)
    DATA_TYPES = {
      U8:  [1, 'C'],  S8:  [1, 'c'],
      U16: [2, 'S>'], u16: [2, 'S<'], S16: [2, 's>'], s16: [2, 's<'],
      U32: [4, 'L>'], u32: [4, 'L<'], S32: [4, 'l>'], s32: [4, 'l<'],
      U64: [8, 'Q>'], u64: [8, 'Q<'], S64: [8, 'q>'], s64: [8, 'q<'],
      U128: [16, :U128], u128: [16, :u128], S128: [16, :S128], s128: [16, :s128],
      F32: [4, 'g'],  f32: [4, 'e'],  F64: [8, 'G'],  f64: [8, 'E'],
    }.freeze

    def self.size_of(type)
      if type.is_a?(Array)
        total = 0
        type.each { |t| total += size_of(t) }
        return total
      end
      raise TypeError, "wrong argument type #{type.class} (expected Symbol)" unless type.is_a?(Symbol)
      entry = DATA_TYPES[type]
      raise ArgumentError, "Invalid type name!" unless entry
      entry[0]
    end

    # 内部コンストラクタ (allocate 経由)。公開 API ではない。
    def __setup(source, offset, size, flags, slice, parent, addr = nil)
      @source = source          # backing String (nil = NULL buffer)
      @offset = offset          # base offset into @source
      @size = size
      @flags = flags
      @slice = slice            # inspect の SLICE 表示
      @parent = parent          # slice の親 Buffer (validity 追跡)
      @parent_gen = parent ? parent.__gen : nil
      @gen = 0                  # free/transfer で bump → 子 slice が invalid 化
      @rel = 0                  # a slice's offset into its parent's view
      @visible = nil            # Storage#source: the String a .for buffer stands for
      @lock_count = 0
      @addr = addr || (source ? ((object_id << 6) & 0xffff_ffff_ffff) | 0x7000_0000_0000 : 0)
      self
    end

    def __gen; @gen; end
    def __root; __storage; end
    def __parent; @parent; end
    def __rel; @rel; end
    def __flags; @flags; end
    def __set_rel(r); @rel = r; self; end
    def __set_visible(v); @visible = v; self; end
    def __visible; @visible; end

    # the Storage at the end of the parent chain (iterative: views nest thousands deep)
    def __storage
      b = self
      while (pb = b.__parent)
        b = pb
      end
      b
    end

    # [storage, absolute offset] while every view on the way fits its parent's current range, else nil
    def __resolve
      return [self, @offset] unless @parent
      chain = []
      b = self
      while (pb = b.__parent)
        chain << b
        b = pb
      end
      abs = b.__offset
      avail = b.size
      i = chain.size - 1
      while i >= 0
        v = chain[i]
        return nil if v.__rel + v.size > avail
        abs += v.__rel
        avail = v.size
        i -= 1
      end
      [b, abs]
    end

    # a slice picks up its Storage's current bytes and its absolute offset; false when it does not fit
    private def __sync
      return true unless @parent
      r = __resolve
      return false unless r
      @source = r[0].__source
      @offset = r[1]
      true
    end

    def source = @parent || @visible
    def __lock_count; @lock_count; end
    def __lock_add(n); @lock_count += n; end
    def __source; @source; end
    def __offset; @offset; end
    def __string_backed; @string_backed; end
    def __mark_string_backed; @string_backed = true; self; end

    def self.__wrap(source, offset, size, flags, slice, parent = nil, addr = nil)
      klass = parent ? Slice : (self <= Storage ? self : Storage)   # a Storage subclass's .map keeps its class
      klass.allocate.__setup(source, offset, size, flags, slice, parent, addr)
    end

    class << self
      # IO::Buffer is the abstract interface: Buffer.new makes a Storage, and the base is never allocated
      def new(*args, **kw, &blk)
        return Storage.new(*args, **kw, &blk) if equal?(IO::Buffer)
        __experimental
        super
      end
      def allocate
        raise TypeError, "allocator undefined for IO::Buffer" if equal?(IO::Buffer)
        __experimental
        super
      end
      # once per process, from CRuby's allocator (Class#new reaches it without calling #allocate)
      private def __experimental
        return if IO::Buffer.instance_variable_get(:@__warned)
        IO::Buffer.instance_variable_set(:@__warned, true)
        return if $VERBOSE.nil? || !Warning[:experimental]
        loc = caller_locations(1, 1)&.first
        Warning.warn("#{loc&.path}:#{loc&.lineno}: warning: IO::Buffer is experimental and both the Ruby and C interface may change in the future!\n", category: :experimental)
      end
    end

    def initialize(size = DEFAULT_SIZE, flags = nil)
      raise TypeError, "not an Integer" unless size.is_a?(Integer)
      raise ArgumentError, "Size can't be negative!" if size < 0
      unless flags.nil?
        raise TypeError, "not an Integer" unless flags.is_a?(Integer)
        raise ArgumentError, "Flags can't be negative!" if flags < 0
      end
      if size == 0
        __setup(nil, 0, 0, 0, false, nil)        # size 0 は flags を丸ごと無視する
      else
        flags ||= 0
        # Ruby 4.1: 矛盾する組み合わせは ArgumentError、足りない分は推論する
        # (4.0 までは「出所が決まらない」= AllocationError だった)。
        raise ArgumentError, "IO::Buffer::EXTERNAL can't be used with IO::Buffer.new!" if (flags & EXTERNAL) != 0
        if (flags & INTERNAL) != 0 && (flags & MAPPED) != 0
          raise ArgumentError, "Flags can't include both IO::Buffer::INTERNAL and IO::Buffer::MAPPED!"
        end
        if (flags & SHARED) != 0 && (flags & PRIVATE) != 0
          raise ArgumentError, "Flags can't include both IO::Buffer::SHARED and IO::Buffer::PRIVATE!"
        end
        if (flags & (SHARED | PRIVATE)) != 0
          if (flags & INTERNAL) != 0
            raise ArgumentError, "IO::Buffer::SHARED and IO::Buffer::PRIVATE require IO::Buffer::MAPPED!"
          end
          flags |= MAPPED                         # SHARED / PRIVATE は MAPPED を含意する
        end
        if (flags & (INTERNAL | MAPPED)) == 0     # 指定が無ければ大きさで決める
          flags |= (size < PAGE_SIZE ? INTERNAL : MAPPED)
        end
        __setup("\0".b * size, 0, size, flags, false, nil)
      end
    end

    # dup/clone は writable な INTERNAL コピーに detach する (CRuby 同様)。
    def initialize_copy(other)
      if other.__parent                                 # a Slice: the same range of the same parent, no bytes copied
        __setup(nil, 0, other.size, 0, true, other.__parent)
        @rel = other.__rel
        return
      end
      data = other.null? ? nil : other.__source.byteslice(other.__offset, other.size)
      __setup(data, 0, other.size, data ? INTERNAL : 0, false, nil)
    end

    # block なし: 文字列内容の read-only なコピー (以後 String を書き換えても
    # buffer には反映されない)。block あり: 元 String を直接指す writable な
    # buffer を渡し、block を抜けたら free する。
    # the buffer's own write into its String, which IO::Buffer.for { } keeps locked against everyone else
    private def __splice(pos, len, str)
      relock = @source.__send__(:__tmpunlock)
      @source.bytesplice(pos, len, str)
      __storage.__map_out(pos, str)
    ensure
      @source.__send__(:__tmplock) if relock
    end

    # A SHARED map is a copy of the file here, so another process's writes reach it through the file: a write
    # goes to the file too, and a read takes the bytes from it first.  (A PRIVATE map keeps its own copy.)
    def __map_shared(io, base); @map_io = io; @map_base = base; self; end
    def __map_out(pos, str)
      @map_io.pwrite(str, @map_base + pos) if @map_io && !@map_io.closed? && !str.empty?
    end
    private def __map_in(pos, len)
      root = __storage
      io = root.instance_variable_get(:@map_io)
      return unless io && !io.closed? && len > 0
      data = io.pread(len, root.instance_variable_get(:@map_base) + pos) rescue return
      @source.bytesplice(pos, data.bytesize, data) unless data.empty?
    end

    def self.for(string)
      raise TypeError, "expected a String" unless string.is_a?(String)
      unless block_given?
        # コピーだが「String がメモリを保持する」性質は同じ: free 後も
        # slice は有効なまま (CRuby と同じ扱い)。
        buffer = __wrap(string.b, 0, string.bytesize, EXTERNAL | READONLY, true).__mark_string_backed
        return buffer.__set_visible(string.frozen? ? string : string.dup.freeze)
      end
      flags = EXTERNAL | (string.frozen? ? READONLY : 0)
      buffer = __wrap(string, 0, string.bytesize, flags, true).__mark_string_backed.__set_visible(string)
      locked = string.__send__(:__tmplock)   # the String can't be modified while the buffer points at it
      begin
        yield buffer
      ensure
        string.__send__(:__tmpunlock) if locked
        buffer.__free_internal       # even when the block froze it (CRuby's C-level cleanup)
      end
    end

    # 一時的な writable external buffer を渡し、block 後にその内容を binary
    # String として返す (buffer 自体は free 済み)。
    def self.string(length)
      raise LocalJumpError, "no block given" unless block_given?
      raise TypeError, "not an Integer" unless length.is_a?(Integer)
      raise RangeError, "bignum too big to convert into 'long'" if length > 0x7fff_ffff_ffff_ffff
      raise ArgumentError, "negative string size (or size too big)" if length < 0
      backing = "\0".b * length
      buffer = __wrap(backing, 0, length, EXTERNAL, true).__mark_string_backed
      begin
        yield buffer
      ensure
        buffer.__free_internal       # even when the block froze it (CRuby's C-level cleanup)
      end
      backing.force_encoding(Encoding::BINARY)
    end

    # mmap の代わりにファイル内容のコピーを持つ (書き戻しはしない)。可否判定
    # と例外は CRuby の io_buffer_map_file に合わせる。
    def self.map(file, size = nil, offset = 0, flags = 0)
      raise TypeError, "not an IO" unless file.respond_to?(:read)
      unless size.nil? || size.is_a?(Integer)
        raise TypeError, "not an Integer"
      end
      raise ArgumentError, "Size can't be negative!" if size && size < 0
      raise ArgumentError, "Size can't be zero!" if size == 0
      unless offset.is_a?(Integer)
        raise TypeError, "no implicit conversion of #{Kernel.__cname(offset)} into Integer"
      end
      raise ArgumentError, "Offset (#{offset}) can't be negative!" if offset < 0
      if offset % MAP_ALIGNMENT != 0
        raise ArgumentError,
              "Offset (#{offset}) must be a multiple of IO::Buffer::MAP_ALIGNMENT (#{MAP_ALIGNMENT})!"
      end
      # 出所と共有モードの矛盾は mmap する前に弾く (CRuby io_buffer_map_file)
      raise ArgumentError, "IO::Buffer::INTERNAL can't be used with IO::Buffer.map!" if (flags & INTERNAL) != 0
      raise ArgumentError, "IO::Buffer::EXTERNAL can't be used with IO::Buffer.map!" if (flags & EXTERNAL) != 0
      if (flags & SHARED) != 0 && (flags & PRIVATE) != 0
        raise ArgumentError, "Flags can't include both IO::Buffer::SHARED and IO::Buffer::PRIVATE!"
      end
      total = file.size
      raise ArgumentError, "Invalid negative or zero file size!" if total <= 0
      # CRuby はサイズ超過を先に見て、その後 offset+size のはみ出しを見る
      if size && size > total
        raise ArgumentError, "Size (#{size}) can't be larger than file size (#{total})"
      end
      if offset >= total
        raise ArgumentError, "Offset (#{offset}) can't be larger than file size (#{total})"
      end
      if size && offset + size > total
        # 許される最大 offset は MAP_ALIGNMENT の倍数に切り下げたもの (CRuby)
        max_off = ((total - size) / MAP_ALIGNMENT) * MAP_ALIGNMENT
        max_off = 0 if max_off < 0
        raise ArgumentError,
              "Offset (#{offset}) can't be larger than #{max_off} for requested size (#{size})"
      end
      # PRIVATE (= copy-on-write) は読み取り専用ファイルでも許される。共有
      # マップだけが書き込み権限を要求する。
      __experimental                             # the Storage is allocated before the mmap (CRuby)
      if (flags & (READONLY | PRIVATE)) == 0 && !__writable_io?(file)
        raise Errno::EACCES, "io_buffer_storage_map_file:mmap"
      end
      size ||= total - offset
      pos = file.pos
      file.seek(offset)
      data = (file.read(size) || "").b
      file.seek(pos)
      data << ("\0".b * (size - data.bytesize)) if data.bytesize < size
      # PRIVATE は copy-on-write の私有ページ: shared でも external でもない。
      base = (flags & PRIVATE) == 0 ? (EXTERNAL | SHARED) : 0
      buf = __wrap(data, 0, size, base | MAPPED | flags, false)
      (flags & PRIVATE) == 0 ? buf.__map_shared(file, offset) : buf
    end

    def self.__writable_io?(file)
      # 空文字列の write は権限を見ない (CRuby も同じ) ので、モードのビットを直接見る
      return file.send(:__io_writable?) if file.is_a?(IO)
      return true unless file.respond_to?(:write)
      begin
        file.write("")     # IO 以外は書き込みを試すしかない
        true
      rescue IOError, SystemCallError
        false
      end
    end
    private_class_method :__writable_io?

    def size; @size; end
    def null?; __storage.__source.nil?; end
    def empty?; @size == 0; end
    def external?; (@flags & EXTERNAL) != 0; end
    def internal?; (@flags & INTERNAL) != 0; end
    def mapped?; (@flags & MAPPED) != 0; end
    def shared?; (@flags & SHARED) != 0; end
    def locked?
      st = __storage
      (st.__flags & LOCKED) != 0 || st.__lock_count > 0
    end
    def private?; (@flags & PRIVATE) != 0; end
    # a view is read-only when a buffer it views is frozen, or its Storage is READONLY (its own freeze is a FrozenError)
    def readonly?
      b = self
      while (pb = b.__parent)
        return true if pb.frozen?
        b = pb
      end
      (b.__flags & READONLY) != 0
    end

    def valid?
      return true unless @parent
      r = __resolve
      !r.nil? && (!r[0].__source.nil? || @size == 0)
    end

    # 親が free / transfer / 縮小された slice への操作は InvalidatedError。
    def __valid!
      raise InvalidatedError, "Buffer has been invalidated!" unless valid? && __sync
    end

    # Only a view of memory it does not own can move forward: a Slice, or an EXTERNAL Storage.
    def advance(n)
      __frozen!
      raise TypeError, "not an Integer" unless n.is_a?(Integer)
      raise ArgumentError, "Amount can't be negative!" if n < 0
      raise AccessError, "Cannot advance an owning buffer!" if !@parent && (@flags & EXTERNAL) == 0
      __valid! if @parent
      raise ArgumentError, "Advance amount exceeds buffer size!" if n > @size
      if @parent
        @rel += n
      else
        @offset += n
      end
      @size -= n
      self
    end

    # Locks nest, and a slice and its root share one lock (Ruby 4.1).
    def locked
      __valid!
      root = __storage
      root.__lock_add(1)
      begin
        yield self
      ensure
        root.__lock_add(-1)
      end
    end

    # Freezing marks the buffer, not the object: its bookkeeping must stay
    # writable for .for's cleanup.  Frozen, it refuses free / resize / transfer
    # (FrozenError) but its bytes stay writable, as in CRuby.
    def freeze; @__frozen = true; self; end
    def frozen?; @__frozen == true; end
    private def __frozen!
      raise FrozenError.new("can't modify frozen #{self.class}: #{inspect}", receiver: self) if @__frozen
    end

    def free
      __frozen!
      __free_internal
    end

    def __free_internal
      raise LockedError, "Buffer is locked!" if locked?
      @gen += 1
      @source = nil
      @visible = nil
      @offset = 0
      @size = 0
      @flags = 0
      @slice = false
      @addr = 0
      self
    end

    def transfer
      __frozen!
      raise LockedError, "Cannot transfer ownership of locked buffer!" if locked?
      moved = self.class.__wrap(@source, @offset, @size, @flags, @slice, nil, @addr)
      moved.__mark_string_backed if @string_backed
      moved.__set_visible(@visible)
      @visible = nil
      @gen += 1
      @source = nil
      @offset = 0
      @size = 0
      @slice = false
      @addr = 0
      moved
    end

    def resize(new_size)
      __frozen!
      return __resize_view(new_size) if @parent
      raise LockedError, "Cannot resize locked buffer!" if locked?
      raise TypeError, "not an Integer" unless new_size.is_a?(Integer)
      raise ArgumentError, "Size can't be negative!" if new_size < 0
      # 外部メモリ (String-backed / 共有マップ) は伸縮できない。free 済み
      # (NULL) なら普通のバッファとして作り直せる。
      if @source && (shared? || (external? && !private?))
        raise AccessError, "Cannot resize external buffer!"
      end
      old = @source ? @source.byteslice(@offset, [@size, new_size].min) : "".b
      if new_size == 0
        @source = nil
        @offset = 0
        @size = 0
      else
        data = old.b
        data << ("\0".b * (new_size - data.bytesize)) if data.bytesize < new_size
        @source = data
        @offset = 0
        @size = new_size
        @slice = false           # 実体を握り直したので slice ではなくなる
        if (@flags & (INTERNAL | MAPPED)) == 0     # NULL からの復帰: サイズで種別を決める
          @flags = (new_size < PAGE_SIZE ? INTERNAL : MAPPED)
        end
      end
      self
    end

    # A slice resizes as a view: it stays inside its parent's current range (no copy,
    # flags and the lock untouched).
    def __resize_view(new_size)
      raise TypeError, "not an Integer" unless new_size.is_a?(Integer)
      raise ArgumentError, "Size can't be negative!" if new_size < 0
      if !@parent.valid? || @rel > @parent.size
        raise InvalidatedError, "Buffer has been invalidated!"
      end
      raise ArgumentError, "Resized slice exceeds its source buffer!" if @rel + new_size > @parent.size
      @size = new_size
      self
    end
    private :__resize_view

    def slice(offset = 0, length = nil)
      raise ArgumentError, "Offset can't be negative!" if offset < 0
      length ||= @size - offset
      raise ArgumentError, "Length can't be negative!" if length < 0
      if offset + length > @size
        raise ArgumentError, "Specified offset+length is bigger than the buffer size!"
      end
      __valid! if @parent
      child = IO::Buffer.__wrap(@source, @offset + offset, length,
                                (@flags & ~(INTERNAL | LOCKED)), true, self)
      child.__set_rel(offset)
      child.__mark_string_backed if @string_backed
      child
    end

    def get_value(type, offset)
      width, fmt = __type(type)
      __valid!
      __bounds(offset, width)
      __map_in(@offset + offset, width)
      bytes = @source.byteslice(@offset + offset, width)
      return __get128(bytes, fmt) if width == 16
      bytes.unpack1(fmt)
    end

    def get_values(types, offset)
      raise ArgumentError, "Argument buffer_types should be an array!" unless types.is_a?(Array)
      types.map do |t|
        v = get_value(t, offset)
        offset += self.class.size_of(t)
        v
      end
    end

    def set_value(type, offset, value)
      width, fmt = __type(type)
      __writable!
      __bounds(offset, width)
      bytes = width == 16 ? __pack128(value, fmt) : __pack_num(value, width, fmt)
      __splice(@offset + offset, width, bytes)
      offset + width
    end

    # 128 bit 整数 (u128 / s128 = little-endian、U128 / S128 = big-endian)
    def __get128(bytes, kind)
      if kind == :u128 || kind == :s128
        lo, hi = bytes.unpack("Q<Q<")
      else
        hi, lo = bytes.unpack("Q>Q>")
      end
      v = (hi << 64) | lo
      v -= (1 << 128) if (kind == :s128 || kind == :S128) && v >= (1 << 127)
      v
    end

    # CRuby の NUM2INT / NUM2UINT / NUM2LL / NUM2ULL / NUM2DBL に合わせた変換
    def __pack_num(value, width, fmt)
      if fmt == 'g' || fmt == 'e' || fmt == 'G' || fmt == 'E'
        return [__to_dbl(value)].pack(fmt)
      end
      unsigned = fmt == fmt.upcase
      kind = width == 8 ? (unsigned ? :ull : :ll) : (unsigned ? :uint : :int)
      n = __to_integer(value, kind)
      [n & ((1 << (8 * width)) - 1)].pack(fmt.upcase)
    end

    def __to_dbl(v)
      case v
      when Float then v
      when Integer then v.to_f
      when nil, true, false, String, Symbol
        raise TypeError, "no implicit conversion of #{__type_name(v)} into Float"
      else
        raise TypeError, "can't convert #{v.class} into Float" unless v.respond_to?(:to_f)
        v.to_f
      end
    end

    def __to_integer(v, kind)
      lo = -(1 << 63)
      hi = (kind == :uint || kind == :ull) ? (1 << 64) : (1 << 63)
      unless v.is_a?(Integer)
        if v.is_a?(Float)
          unless v >= lo && v < hi
            what = kind == :ll ? "long long" : kind == :ull ? "unsigned long long" : "integer"
            raise RangeError, "float #{'%.10g' % v} out of range of #{what}"
          end
          v = v.to_i
        else
          if v.nil? || v == true || v == false || !v.respond_to?(:to_int)
            raise TypeError, "no implicit conversion of #{v.nil? || v == true || v == false ? __type_name(v) : v.class} into Integer"
          end
          v = v.to_int
        end
      end
      case kind
      when :ll
        raise RangeError, "bignum too big to convert into 'long long'" unless v >= lo && v < hi
      when :ull
        unless v >= lo && v < hi
          raise RangeError, "bignum too big to convert into 'unsigned long long'" if v.abs >= (1 << 64)
          raise RangeError, "bignum out of range of unsigned long long"
        end
      when :int
        raise RangeError, "bignum too big to convert into 'long'" unless v >= lo && v < hi
        raise RangeError, "integer #{v} too big to convert to 'int'" if v > 0x7fff_ffff
        raise RangeError, "integer #{v} too small to convert to 'int'" if v < -0x8000_0000
      else
        unless v >= lo && v < hi
          raise RangeError, "bignum too big to convert into 'unsigned long'" if v.abs >= (1 << 64)
          raise RangeError, "bignum out of range of unsigned long"
        end
        raise RangeError, "integer #{v} too big to convert to 'unsigned int'" if v > 0xffff_ffff
        raise RangeError, "integer #{v} too small to convert to 'unsigned int'" if v < -0x8000_0000
      end
      v
    end

    def __pack128(value, kind)
      raise TypeError, "not an integer" unless value.is_a?(Integer)
      if kind == :s128 || kind == :S128
        if value >= (1 << 127) || value < -(1 << 127)
          raise RangeError, "bignum too big to convert into 'signed 128-bit integer'"
        end
      else
        raise RangeError, "negative integer cannot be converted to unsigned 128-bit integer" if value < 0
        raise RangeError, "bignum too big to convert into 'unsigned 128-bit integer'" if value >= (1 << 128)
      end
      lo = value & 0xffff_ffff_ffff_ffff
      hi = (value >> 64) & 0xffff_ffff_ffff_ffff
      (kind == :u128 || kind == :s128) ? [lo, hi].pack("Q<Q<") : [hi, lo].pack("Q>Q>")
    end

    def set_values(types, offset, values)
      raise ArgumentError, "Argument buffer_types should be an array!" unless types.is_a?(Array)
      raise ArgumentError, "Argument values should be an array!" unless values.is_a?(Array)
      raise ArgumentError, "Argument buffer_types and values should have the same length!" unless types.size == values.size
      i = 0
      while i < types.size
        offset = set_value(types[i], offset, values[i])
        i += 1
      end
      offset
    end

    NO_COUNT = Object.new.freeze

    def each(type = :U8, offset = 0, count = NO_COUNT)
      return enum_for(:each, type, offset, count) unless block_given?
      offset, count, width = __each_args(type, offset, count)
      while count > 0
        yield offset, get_value(type, offset)
        offset += width
        count -= 1
      end
      self
    end

    def values(type = :U8, offset = 0, count = NO_COUNT)
      offset, count, width = __each_args(type, offset, count)
      result = []
      while count > 0
        result << get_value(type, offset)
        offset += width
        count -= 1
      end
      result
    end

    # [offset, count, width]。count == 0 のときは型も範囲も検査しない（CRuby と同じ）
    def __each_args(type, offset, count)
      offset = __chk_offset(offset)
      unless count.equal?(NO_COUNT)
        raise TypeError, "not an Integer" unless count.is_a?(Integer)
        raise ArgumentError, "Count can't be negative!" if count < 0
        raise RangeError, "bignum too big to convert into 'unsigned long long'" if count >= (1 << 64)
        return [offset, 0, 1] if count == 0
      end
      width = self.class.size_of(type)
      raise ArgumentError, "The given offset is bigger than the buffer size!" if offset > @size
      count = (@size - offset) / width if count.equal?(NO_COUNT)
      [offset, count, width]
    end

    def each_byte(offset = 0, count = nil)
      return enum_for(:each_byte, offset, count) unless block_given?
      remaining = count || (@size - offset)
      while remaining > 0
        yield get_value(:U8, offset)
        offset += 1
        remaining -= 1
      end
      self
    end

    def get_string(offset = 0, length = nil, encoding = Encoding::BINARY)
      __valid!
      raise ArgumentError, "Offset can't be negative!" if offset < 0
      length ||= @size - offset
      raise ArgumentError, "Length can't be negative!" if length < 0
      if offset + length > @size
        raise ArgumentError, "Specified offset+length is bigger than the buffer size!"
      end
      __map_in(@offset + offset, length) if @source
      s = @source ? @source.byteslice(@offset + offset, length) : ""
      s.force_encoding(encoding)
    end

    # Ruby 4.1: set bits in [offset, offset+length).  get_string already does
    # the bounds checking (and its exact ArgumentError messages).
    def bit_count(offset = 0, length = nil)
      get_string(offset, length).bit_count
    end

    def set_string(string, offset = 0, length = nil, source_offset = 0)
      raise TypeError, "expected a String" unless string.is_a?(String)
      __writable!
      raise ArgumentError, "Offset can't be negative!" if offset < 0
      length ||= string.bytesize - source_offset
      if offset + length > @size
        raise ArgumentError, "Specified offset+length is bigger than the buffer size!"
      end
      __splice(@offset + offset, length, string.byteslice(source_offset, length))
      length
    end

    def clear(value = 0, offset = 0, length = nil)
      __writable!
      length ||= @size - offset
      if offset < 0 || length < 0 || offset + length > @size
        raise ArgumentError, "Specified offset+length is bigger than the buffer size!"
      end
      __splice(@offset + offset, length, (value & 0xff).chr.b * length) if length > 0
      self
    end

    def copy(source, offset = 0, length = nil, source_offset = 0)
      __writable!
      src = source.is_a?(String) ? source : source.get_string
      length ||= src.bytesize - source_offset
      set_string(src, offset, length, source_offset)
    end

    def <=>(other)
      unless other.is_a?(IO::Buffer)
        raise TypeError, "wrong argument type #{__type_name(other)} (expected IO::Buffer)"
      end
      shorter = @size < other.size ? @size : other.size
      i = 0
      while i < shorter
        d = get_value(:U8, i) - other.get_value(:U8, i)
        return d unless d == 0
        i += 1
      end
      @size <=> other.size
    end

    def ==(other)
      unless other.is_a?(IO::Buffer)
        raise TypeError, "wrong argument type #{__type_name(other)} (expected IO::Buffer)"
      end
      @size == other.size && (@size == 0 || get_string == other.get_string)
    end

    # mask を繰り返し適用する elementwise 論理演算 (CRuby: mask is cycled)。
    def __mask_op(mask)
      unless mask.is_a?(IO::Buffer)
        raise TypeError, "wrong argument type #{__type_name(mask)} (expected IO::Buffer)"
      end
      raise MaskError, "Zero-length mask given!" if mask.size == 0
      result = IO::Buffer.new(@size == 0 ? 0 : @size)
      i = 0
      msize = mask.size
      while i < @size
        result.set_value(:U8, i, yield(get_value(:U8, i), mask.get_value(:U8, i % msize)))
        i += 1
      end
      result
    end

    def &(mask); __mask_op(mask) { |a, b| a & b }; end
    def |(mask); __mask_op(mask) { |a, b| a | b }; end
    def ^(mask); __mask_op(mask) { |a, b| a ^ b }; end

    def ~
      result = IO::Buffer.new(@size == 0 ? 0 : @size)
      i = 0
      while i < @size
        result.set_value(:U8, i, ~get_value(:U8, i) & 0xff)
        i += 1
      end
      result
    end

    def and!(mask); __mask_op!(mask) { |a, b| a & b }; end
    def or!(mask);  __mask_op!(mask) { |a, b| a | b }; end
    def xor!(mask); __mask_op!(mask) { |a, b| a ^ b }; end

    def __mask_op!(mask)
      unless mask.is_a?(IO::Buffer)
        raise TypeError, "wrong argument type #{__type_name(mask)} (expected IO::Buffer)"
      end
      raise MaskError, "Zero-length mask given!" if mask.size == 0
      __writable!
      if @size > 0 && mask.valid?
        mr = mask.__resolve
        mine = __resolve
        if mr && mine && mr[0].equal?(mine[0]) && mr[1] < mine[1] + @size && mine[1] < mr[1] + mask.size
          raise MaskError, "Mask overlaps source buffer!"
        end
      end
      i = 0
      msize = mask.size
      while i < @size
        set_value(:U8, i, yield(get_value(:U8, i), mask.get_value(:U8, i % msize)))
        i += 1
      end
      self
    end

    def not!
      __writable!
      i = 0
      while i < @size
        set_value(:U8, i, ~get_value(:U8, i) & 0xff)
        i += 1
      end
      self
    end

    # limit を与えると先頭 limit バイトだけ出し、残数を末尾に注記する
    # (#inspect が 256 バイトで打ち切るのに使う)。
    def hexdump(limit = nil)
      lines = []
      off = 0
      stop = (limit && limit < @size) ? limit : @size
      while off < stop
        n = stop - off
        n = 16 if n > 16
        hex = "".b
        asc = "".b
        j = 0
        while j < n
          b = get_value(:U8, off + j)
          hex << format("%02x ", b)
          asc << (b >= 32 && b < 127 ? b.chr : ".")
          j += 1
        end
        lines << format("0x%08x  %-47s %s", off, hex.rstrip, asc)
        off += 16
      end
      lines << "(and #{@size - stop} more bytes not printed)" if stop < @size
      lines.join("\n")
    end

    # CRuby の flag 表示順: NULL EXTERNAL INTERNAL MAPPED SHARED LOCKED PRIVATE
    # READONLY SLICE
    def __flags_string
      st = __storage
      f = @parent ? (st.__flags & ~(INTERNAL | LOCKED)) : @flags
      names = []
      names << "NULL" if st.__source.nil?
      names << "EXTERNAL" if (f & EXTERNAL) != 0
      names << "INTERNAL" if (f & INTERNAL) != 0
      names << "MAPPED" if (f & MAPPED) != 0
      names << "SHARED" if (f & SHARED) != 0
      names << "LOCKED" if locked?
      names << "PRIVATE" if (f & PRIVATE) != 0
      names << "READONLY" if readonly?
      names << "SLICE" if @slice
      names.join(" ")
    end

    def to_s
      format("#<%s 0x%016x+%d %s>", self.class, @addr, @size, __flags_string)
    end

    def inspect
      s = to_s
      s = s + "\n" + hexdump(256) if @size > 0 && @source
      s
    end

    # Ruby 4.1 swapped the order to (offset, length) and made an explicit
    # length of 0 mean zero bytes (it used to mean "to the end of the buffer").
    def read(io, offset = 0, length = nil)
      offset, length = __io_range(offset, length)
      io = __to_io(io)
      __io_writable!
      __io_check_range(offset, length)
      return 0 if length == 0
      __io_errno do
        data = __read_some(io, length)
        next data if data.is_a?(Integer)   # -errno (a non-blocking read with no data)
        next 0 if data.nil?
        set_string(data, offset)
      end
    end

    # CRuby reads once with read(2): a non-blocking IO with no data answers -EAGAIN, a blocking one waits for some bytes
    def __read_some(io, length)
      if io.respond_to?(:nonblock?) && io.nonblock?
        d = io.read_nonblock(length, exception: false)
        return -Errno::EAGAIN::Errno if d == :wait_readable
        d
      else
        io.read(length)
      end
    end

    def write(io, offset = 0, length = nil)
      offset, length = __io_range(offset, length)
      io = __to_io(io)
      raise InvalidatedError, "Buffer is invalid!" unless valid?
      __io_check_range(offset, length)
      return 0 if length == 0
      __io_errno { io.write(get_string(offset, length)) }
    end

    def pread(io, from, offset = 0, length = nil)
      from = __to_int(from)
      offset, length = __io_range(offset, length)
      io = __to_io(io)
      __io_writable!
      __io_check_range(offset, length)
      return 0 if length == 0
      __io_errno do
        pos = io.pos
        io.seek(from)
        data = io.read(length)
        io.seek(pos)
        next 0 if data.nil?
        set_string(data, offset)
      end
    end

    def pwrite(io, to, offset = 0, length = nil)
      to = __to_int(to)
      offset, length = __io_range(offset, length)
      io = __to_io(io)
      raise InvalidatedError, "Buffer is invalid!" unless valid?
      __io_check_range(offset, length)
      return 0 if length == 0
      __io_errno do
        pos = io.pos
        io.seek(to)
        n = io.write(get_string(offset, length))
        io.seek(pos)
        n
      end
    end

    # the offset in the file is checked before any I/O (a pipe's ESPIPE must not hide a bad argument)
    def __to_int(v)
      raise TypeError, "no implicit conversion of #{__type_name(v)} into Integer" unless v.respond_to?(:to_int)
      v.to_int
    end

    def __to_io(io)
      r = IO.try_convert(io)
      raise TypeError, "no implicit conversion of #{__type_name(io)} into IO" if r.nil?
      r
    end

    # CRuby takes Integers only here (no to_int). The default length needs offset <= size; an explicit length goes
    # through __io_check_range, so the two cases word the error differently.
    def __io_range(offset, length)
      offset = 0 if offset.nil?
      raise TypeError, "not an Integer" unless Integer === offset
      raise ArgumentError, "Offset can't be negative!" if offset < 0
      if length.nil?
        raise ArgumentError, "The given offset is bigger than the buffer size!" if offset > @size
        length = @size - offset
      else
        raise TypeError, "not an Integer" unless Integer === length
        raise ArgumentError, "Length can't be negative!" if length < 0
      end
      [offset, length]
    end

    def __io_check_range(offset, length)
      raise ArgumentError, "Specified offset+length is bigger than the buffer size!" if offset + length > @size
    end

    # like __writable! but a freed buffer is no error (CRuby: a zero-length read on it is 0)
    def __io_writable!
      __frozen!
      raise AccessError, "Buffer is not writable!" if readonly?
      raise InvalidatedError, "Buffer is invalid!" unless valid?
    end

    # an errno from the I/O (EBADF for a wrong-mode IO, ESPIPE for pread on a pipe, ...) is returned negated, as CRuby does
    def __io_errno
      yield
    rescue SystemCallError => e
      -e.errno
    rescue IOError => e
      raise unless e.message.start_with?("not opened for")
      -Errno::EBADF::Errno
    end

    # 例外メッセージ用の型名: nil/true/false はクラス名でなくリテラル表記
    # (CRuby の rb_builtin_class_name と同じ)。
    def __type_name(obj)
      case obj
      when nil then "nil"
      when true then "true"
      when false then "false"
      else obj.class.to_s
      end
    end

    def __type(type)
      raise TypeError, "wrong argument type #{type.class} (expected Symbol)" unless type.is_a?(Symbol)
      entry = DATA_TYPES[type]
      raise ArgumentError, "Invalid type name!" unless entry
      entry
    end

    def __chk_offset(offset)
      raise TypeError, "not an Integer" unless offset.is_a?(Integer)
      raise ArgumentError, "Offset can't be negative!" if offset < 0
      raise RangeError, "bignum too big to convert into 'unsigned long long'" if offset >= (1 << 64)
      offset
    end

    def __bounds(offset, width)
      __chk_offset(offset)
      if offset + width > @size
        raise ArgumentError, "Type extends beyond end of buffer! (offset=#{offset} > size=#{@size})"
      end
    end

    def __writable!
      __valid!
      __frozen!
      raise AccessError, "Buffer is not writable!" if readonly? || @source.nil?
    end

    private :__each_args, :__get128, :__pack128, :__pack_num, :__to_dbl, :__to_integer, :__chk_offset, :__mask_op, :__mask_op!, :__type, :__type_name, :__bounds, :__writable!, :__io_writable!, :__io_check_range

    class Storage < Buffer
    end

    class Slice < Buffer
      def initialize(parent, offset = 0, length = nil)
        raise TypeError, "wrong argument type #{__type_name(parent)} (expected IO::Buffer)" unless parent.is_a?(IO::Buffer)
        s = parent.slice(offset, length)
        __setup(s.__source, s.__offset, s.size, s.__flags, true, parent)
        @rel = s.__rel
        __mark_string_backed if s.__string_backed
      end
      undef_method :internal?, :external?, :mapped?, :shared?, :private?, :free, :transfer
      class << self
        undef_method :for, :map, :string
      end
    end
  end
end
