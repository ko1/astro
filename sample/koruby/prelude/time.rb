# Time — methods layered on the C core (strftime/subsec/to_i/Time.at/utc?).
class Time
  # Truncate the time to ndigits decimal places, exactly (Time#+ takes the Rational
  # difference, so the zone and any digits below one ns are kept as CRuby does).
  # NUM2LONG on the digits (nil is 0; a Float / Rational is truncated)
  private def __time_ndigits(nd)
    nd = 0 if nil.equal?(nd)
    unless Integer === nd
      raise TypeError, "no implicit conversion of #{Kernel.__cname(nd)} into Integer" unless Kernel.__resp(nd, :to_int)
      nd = nd.to_int
    end
    raise RangeError, "bignum too big to convert into 'long'" if nd.bit_length > 63
    nd
  end

  def floor(ndigits = 0)
    ndigits = __time_ndigits(ndigits)
    raise ArgumentError, "negative ndigits given" if ndigits < 0
    return self + 0 if ndigits >= 9 && !@__subns     # a new plain Time, as CRuby
    r = to_r
    s = 10r ** ndigits
    self + ((r * s).floor / s - r)
  end

  def ceil(ndigits = 0)
    ndigits = __time_ndigits(ndigits)
    raise ArgumentError, "negative ndigits given" if ndigits < 0
    return self + 0 if ndigits >= 9 && !@__subns
    r = to_r
    s = 10r ** ndigits
    self + ((r * s).ceil / s - r)
  end

  # ISO-8601 / W3C XML Schema timestamp.  "Z" for UTC, else "+HH:MM".
  def iso8601(fraction_digits = 0)
    fraction_digits = Kernel.__num2long(fraction_digits) # NUM2LONG: 1.9 -> 1
    y = year
    s = format("%s-%02d-%02dT%02d:%02d:%02d", y < 0 ? format("-%04d", -y) : format("%04d", y), month, day, hour, min, sec)
    if fraction_digits > 0
      frac = (subsec * (10 ** fraction_digits)).floor
      s += "." + frac.to_s.rjust(fraction_digits, "0")
    end
    s + (utc? ? "Z" : strftime("%:z"))
  end
  alias xmlschema iso8601

  def deconstruct_keys(keys)
    all = { year: year, month: month, day: day, yday: yday, wday: wday,
            hour: hour, min: min, sec: sec, subsec: subsec, dst: dst?, zone: zone }
    return all if nil.equal?(keys)
    raise TypeError, "wrong argument type #{Kernel.__cls(keys)} (expected Array or nil)" unless Array === keys
    h = {}
    keys.each { |k| h[k] = all[k] if all.key?(k) }
    h
  end

end

class Time
  # Marshal format: two little-endian 32-bit words.  The high bit of the first
  # marks the "broken-down" form — utc flag, year-1900, month-1, mday and hour
  # in the first word; min, sec and usec in the second.  A zone offset rides on
  # the payload String as @offset / @zone, which Marshal attaches before _load.
  # A year outside 1900..1900+0xffff is clamped there and its distance appended
  # (a marshaled length, then little-endian bytes), as CRuby's time_mdump.
  def _dump(limit = -1)
    g = utc? ? self : getutc          # the broken-down fields are always UTC
    y = g.year
    ext = nil
    if y > 1900 + 0xffff then ext = y - (1900 + 0xffff); y = 1900 + 0xffff
    elsif y < 1900 then ext = 1900 - y; y = 1900
    end
    p = (1 << 31) | ((utc? ? 1 : 0) << 30) | ((y - 1900) << 14) |
        ((g.mon - 1) << 10) | (g.mday << 5) | g.hour
    s = (g.min << 26) | (g.sec << 20) | g.usec
    str = [p & 0xff, (p >> 8) & 0xff, (p >> 16) & 0xff, (p >> 24) & 0xff,
           s & 0xff, (s >> 8) & 0xff, (s >> 16) & 0xff, (s >> 24) & 0xff].pack("C*")
    if ext
      eb = []
      while ext > 0 do eb << (ext & 0xff); ext >>= 8 end
      raise ArgumentError, "year too #{y == 1900 ? 'small' : 'big'} to marshal: #{g.year} UTC" if eb.size > 122
      str << [eb.size + 5].pack("C") << eb.pack("C*")
    end
    str
  end

  def self._load(str)
    b = str.unpack("C*")
    raise TypeError, "marshaled time format differ" unless b.length >= 8
    p = b[0] | (b[1] << 8) | (b[2] << 16) | (b[3] << 24)
    s = b[4] | (b[5] << 8) | (b[6] << 16) | (b[7] << 24)
    return Time.at(p, s) if (p & (1 << 31)).zero?      # plain epoch seconds + usec
    utc = !(p & (1 << 30)).zero?
    year = ((p >> 14) & 0xffff) + 1900
    if b.length > 8                                    # the year's distance beyond 1900 / 1900+0xffff
      ys = b[8] - 5
      raise TypeError, "marshaled time format differ" if b[8] < 6 || b[8] > 127 || ys > b.length - 9
      ext = 0
      ys.times { |i| ext |= b[9 + i] << (8 * i) }
      year = year == 1900 ? year - ext : year + ext
    end
    mon = (p >> 10) & 0xf
    if mon >= 12 then mon -= 12; year += 1 end         # a broken month carries into the year (CRuby)
    t = Time.utc(year, mon + 1,
                 (p >> 5) & 0x1f, p & 0x1f,
                 (s >> 26) & 0x3f, (s >> 20) & 0x3f, s & 0xfffff)
    return t if utc
    t   # Marshal applies the :offset pseudo-ivar; a bare _load sees UTC fields
  end
  private :_dump
  private_class_method :_load

  # eql? compares the instant (seconds + nanoseconds), so hash must too.
  def hash
    @__subns ? [to_i, nsec, @__subns].hash : [to_i, nsec].hash
  end

  # The seconds/nanoseconds/zone live in these ivars; CRuby keeps them out of
  # reach in a native struct, so they must not show up as user ivars.  Named
  # exactly, so a user's own @__foo on a Time is still reported.
  TIME_INTERNAL_IVARS__ = %i[@__t @__s @__ns @__subns @__utc @__off @__offx @__tz].freeze
  private_constant :TIME_INTERNAL_IVARS__
  def instance_variables = super - TIME_INTERNAL_IVARS__
end
