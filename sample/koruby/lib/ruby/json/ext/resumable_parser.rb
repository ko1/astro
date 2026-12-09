# frozen_string_literal: true

# Pure-Ruby port of JSON::ResumableParser from json 3.2.0's ext/json/ext/parser/parser.c.
# It is the same frame-driven state machine as the C code: the top frame's
# phase says what comes next, so a parse can stop at any value boundary
# (input ended) and continue when more input is fed with #<<.
module JSON
  class ResumableParser
    EOS_TAG = Object.new.freeze # :nodoc:
    EOS_MARK = Object.new.freeze # :nodoc:

    # json_frame_type == the phase a container is in after a value
    ROOT = 0 # :nodoc:
    ARRAY = 1 # :nodoc:
    OBJECT = 2 # :nodoc:
    # phases (DONE / ARRAY_COMMA / OBJECT_COMMA are equal to the frame types)
    DONE = 0 # :nodoc:
    ARRAY_COMMA = 1 # :nodoc:
    OBJECT_COMMA = 2 # :nodoc:
    VALUE = 3 # :nodoc:
    OBJECT_KEY = 4 # :nodoc:
    OBJECT_COLON = 5 # :nodoc:

    # The scanner of Ext::ParserConfig::Parse over a persistent buffer.
    # A frame is [type, phase, value_stack_head, start_offset].
    class Scanner < Ext::ParserConfig::Parse # :nodoc:
      attr_accessor :frames, :values, :buffer
      attr_reader :pos, :len

      def initialize(config)
        super(config, '')
        @resumable = true
        @frames = []
        @values = []
        @buffer = nil
        @b = ''.b
      end

      def set_buffer(buf, pos)
        @buffer = buf
        @b = buf || ''.b
        @len = @b.bytesize
        @pos = pos
      end

      def reset
        @buffer = nil
        @b = ''.b
        @len = @pos = 0
        @frames = []
        @values = []
        @nesting = 0
      end

      def at_eos? = @pos >= @len

      def convert(str) = convert_encoding(str)

      def eat_plain_whitespace
        b = @b
        pos = @pos
        while (c = b.getbyte(pos)) && (c == 32 || c == 10 || c == 13 || c == 9)
          pos += 1
        end
        @pos = pos
      end

      def raise_eos(format, at = @pos)
        @pos = at
        throw EOS_TAG, EOS_MARK
      end

      # line and columns can't be accurate in resumable mode
      def raise_error(message, dup_key)
        e = ParserError.new(message.b.force_encoding(UTF_8))
        e.instance_variable_set(:@line, 0)
        e.instance_variable_set(:@column, 0)
        e.instance_variable_set(:@json_path, json_path(dup_key))
        raise e
      end

      def json_path(dup_key)
        path = []
        frames = @frames
        values = @values
        (1...frames.size).each do |depth|
          frame = frames[depth]
          innermost = depth == frames.size - 1
          child_head = innermost ? values.size : frames[depth + 1][2]
          count = child_head - frame[2]
          if frame[0] == ARRAY
            path << (frame[1] == ARRAY_COMMA ? count - 1 : count)
          elsif innermost && !NO_KEY.equal?(dup_key)
            path << dup_key
          elsif count.odd?
            path << values[child_head - 1]
          elsif frame[1] == OBJECT_COMMA && count >= 2
            path << values[child_head - 2]
          else
            break
          end
        end
        path
      end

      def push_value(value)
        value = @on_load.call(value) if @on_load
        @values << value
      end

      def peek = @b.getbyte(@pos) || 0

      def decode_array(count)
        array = count == 0 ? [] : @values.pop(count)
        array.freeze if @freeze
        array
      end

      def decode_object(count)
        pairs = count == 0 ? [] : @values.pop(count)
        object = {}
        i = 0
        while i < count
          object[pairs[i]] = pairs[i + 1]
          i += 2
        end
        if object.size < count / 2 && !@allow_duplicate_key
          seen = {}
          dup = nil
          i = 0
          while i < count
            n = seen.size
            seen[pairs[i]] = true
            if seen.size == n
              dup = pairs[i]
              break
            end
            i += 2
          end
          dup = dup.name if Symbol === dup
          @values.concat(pairs) # the error's json_path still sees them
          raise_error("duplicate key #{dup.inspect}", dup)
        end
        object.freeze if @freeze
        object
      end

      def completed(frame) = frame[1] = frame[0]

      # json_parse_any() in resumable mode; true once a document is complete.
      def parse_any
        frame = @frames.last
        phase = frame[1]
        while true
          case phase
          when VALUE
            skip_ws
            if @allow_trailing_comma && frame[0] == ARRAY && peek == 93
              phase = ARRAY_COMMA
              next
            end
            value_start = @pos
            case peek
            when 110 then match_keyword('null'); value = nil
            when 116 then match_keyword('true'); value = true
            when 102 then match_keyword('false'); value = false
            when 78
              raise_syntax('unexpected token %s') unless @allow_nan
              match_keyword('NaN')
              value = Float::NAN
            when 73
              raise_syntax('unexpected token %s') unless @allow_nan
              match_keyword('Infinity')
              value = Float::INFINITY
            when 45, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57
              value = parse_number(peek)
            when 34
              value = catch(EOS_TAG) { parse_string(false) }
              if EOS_MARK.equal?(value)
                @pos = value_start
                return false
              end
            when 91
              @pos += 1
              skip_ws(value_start)
              if peek == 93
                @pos += 1
                value = []
                value.freeze if @freeze
              elsif at_eos?
                @pos = value_start
                return false
              else
                nest_in
                frame = [ARRAY, VALUE, @values.size, 0]
                @frames << frame
                phase = VALUE
                next
              end
            when 123
              @pos += 1
              skip_ws(value_start)
              if peek == 125
                @pos += 1
                value = {}
                value.freeze if @freeze
              elsif at_eos?
                @pos = value_start
                return false
              else
                nest_in
                frame = [OBJECT, OBJECT_KEY, @values.size, value_start]
                @frames << frame
                phase = OBJECT_KEY
                next
              end
            when 0
              return false if at_eos?
              raise_syntax('unexpected NULL byte: %s')
            else
              raise_syntax('unexpected character: %s')
            end
            push_value(value)
            phase = completed(frame)
            return true if phase == DONE
          when OBJECT_KEY
            skip_ws
            if @allow_trailing_comma && peek == 125
              phase = OBJECT_COMMA
              next
            end
            start = @pos
            if peek == 34
              key = catch(EOS_TAG) { parse_string(true) }
              if EOS_MARK.equal?(key)
                @pos = start
                return false
              end
              push_value(key)
              phase = frame[1] = OBJECT_COLON
            elsif at_eos?
              return false
            elsif @values.size - frame[2] == 0
              raise_syntax('expected object key, got %s')
            else
              raise_syntax('expected object key, got: %s')
            end
          when OBJECT_COLON
            skip_ws
            if peek == 58
              @pos += 1
              phase = frame[1] = VALUE
            elsif at_eos?
              return false
            elsif @values.size - frame[2] == 1
              raise_syntax("expected ':' after object key")
            else
              raise_syntax("expected ':' after object key, got: %s")
            end
          when ARRAY_COMMA
            skip_ws
            c = peek
            if c == 44
              @pos += 1
              phase = frame[1] = VALUE
            elsif c == 93
              @pos += 1
              count = @values.size - frame[2]
              @nesting -= 1
              push_value(decode_array(count))
              @frames.pop
              frame = @frames.last
              phase = completed(frame)
              return true if phase == DONE
            elsif at_eos?
              return false
            else
              raise_syntax("expected ',' or ']' after array value")
            end
          when OBJECT_COMMA
            skip_ws
            c = peek
            if c == 44
              @pos += 1
              phase = frame[1] = OBJECT_KEY
            elsif c == 125
              @pos += 1
              @nesting -= 1
              count = @values.size - frame[2]
              final = @pos
              @pos = frame[3] # rewind in case an error is raised
              object = decode_object(count)
              @pos = final
              push_value(object)
              @frames.pop
              frame = @frames.last
              phase = completed(frame)
              return true if phase == DONE
            elsif at_eos?
              return false
            else
              raise_syntax("expected ',' or '}' after object value, got: %s")
            end
          end
        end
      end

      # ResumableParser#partial_value: folds the open containers of copies of the stacks.
      def partial_value
        return nil if @values.empty?
        saved = [@frames, @values]
        frame = @frames.last
        @frames = @frames.dup
        @values = @values.dup
        begin
          @values << nil if frame[0] == OBJECT && (frame[1] == VALUE || frame[1] == OBJECT_COLON)
          while true
            frame = @frames.last
            case frame[0]
            when ROOT
              return @values.last
            when ARRAY
              push_value(decode_array(@values.size - frame[2]))
              @frames.pop
            else
              push_value(decode_object(@values.size - frame[2]))
              @frames.pop
            end
          end
        ensure
          @frames, @values = saved
        end
      end
    end

    # Creates a new JSON::ResumableParser instance; +opts+ are the parsing options.
    #
    # A ResumableParser is able to parse partial documents and resume parsing later
    # when more of the document is provided.
    def initialize(*args, **kw)
      raise FrozenError.new("can't modify frozen #{self.class}: #{inspect}", receiver: self) if frozen?
      raise TypeError, 'already initialized parser' if @initialized
      @initialized = true
      args << kw unless kw.empty?
      if args.size > 1 || (args.size == 1 && !(Hash === args[0]))
        raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 0)"
      end
      @config = Ext::ParserConfig.new(args[0])
      @scanner = Scanner.new(@config)
      @parsed_bytes = 0
      @incomplete_bytes = 0
      @complete = false
      @in_use = false
    end

    def inspect = Kernel.instance_method(:to_s).bind_call(self) # :nodoc:

    # Appends the given string to the parser's buffer.
    def <<(str)
      check_frozen
      sc = acquire(false)
      str = sc.convert(str)
      return self if str.bytesize == 0

      buffer = sc.buffer
      offset = sc.pos
      remaining = sc.len - sc.pos
      if remaining == 0
        buffer = str
        offset = 0
      else
        size = sc.len
        consumed = size - remaining
        if consumed > size / 2 && size >= 512
          buffer = buffer.byteslice(consumed, remaining)
          offset = 0
        end
        buffer = buffer.b << str
      end
      sc.set_buffer(buffer, offset)
      self
    end

    # Attempts to parse a JSON document from the internal buffer.  Returns whether
    # a complete document could be parsed; raises JSON::ParserError on invalid syntax.
    def parse
      sc = acquire(true)
      if @complete
        @parsed_bytes = 0
        @incomplete_bytes = 0
        @complete = false
      end

      unless sc.buffer
        @in_use = false
        return false
      end

      sc.frames << [ROOT, VALUE, 0, 0] if sc.frames.empty?
      frame = sc.frames.last
      if frame[1] == DONE
        frame[1] = VALUE
        sc.values.pop
      end

      initial = sc.pos
      error = nil
      begin
        r = catch(EOS_TAG) { sc.parse_any }
        @complete = EOS_MARK.equal?(r) ? false : r
      rescue Exception => e # rubocop:disable Lint/RescueException
        error = e
        @complete = true # a parse error is considered complete
      end

      @parsed_bytes += sc.pos - initial
      @incomplete_bytes = @complete ? 0 : sc.len - sc.pos

      sc.eat_plain_whitespace
      if sc.at_eos?
        sc.set_buffer(nil, 0)
      end
      @in_use = false

      raise error if error
      @complete
    end

    # Returns whether a parsed value is available.
    def value?
      sc = acquire(false)
      !sc.values.empty? && !sc.frames.empty? && sc.frames.last[1] == DONE
    end

    # Returns and consumes the last parsed value; ArgumentError if there is none.
    def value
      sc = acquire(false)
      frame = sc.frames.last
      if frame && frame[1] == DONE
        result = sc.values.pop
        sc.frames.pop
        return result
      end
      raise ArgumentError, 'no ready value'
    end

    # Entirely resets the parser state and buffer.
    def clear
      sc = acquire(false)
      sc.reset
      @complete = true
      @parsed_bytes = 0
      @incomplete_bytes = 0
      self
    end

    # Returns the Ruby objects parsed up to this point.
    def partial_value
      sc = acquire(true)
      begin
        sc.partial_value
      ensure
        @in_use = false
      end
    end

    # Returns whether a document is currently under construction.
    def partial_value?
      sc = @scanner
      !sc.values.empty? && sc.frames.last[1] != DONE
    end

    # Returns a string containing what remains to be parsed in the buffer.
    def rest
      sc = @scanner
      return String.new('', encoding: Encoding::UTF_8) unless sc.buffer
      sc.buffer.byteslice(sc.pos, sc.len - sc.pos).force_encoding(Encoding::UTF_8)
    end

    # Returns whether the internal buffer has been entirely consumed.
    def eos? = @scanner.at_eos?

    # Returns the number of bytes parsed since the start of the current partial value.
    def parsed_bytes = @parsed_bytes + @incomplete_bytes

    private

    def check_frozen
      raise FrozenError.new("can't modify frozen #{self.class}: #{inspect}", receiver: self) if frozen?
    end

    def acquire(lock)
      raise TypeError, 'uninitialized parser' unless @scanner
      raise ArgumentError, "ResumableParser can't be used recursively" if @in_use
      @in_use = true if lock
      @scanner
    end
  end
end
