# Minimal Encoding: enough for constant references and identity comparison so
# specs that mention Encoding::X in setup don't crash.  Per-string encoding
# tracking is out of scope (String#encoding returns UTF-8, the default).
class Encoding
  def initialize(name); @name = name; end
  def name; @name; end
  def to_s; @name; end
  def inspect
    s = @name == "ASCII-8BIT" ? +"#<Encoding:BINARY (ASCII-8BIT)>" : "#<Encoding:" + @name + (dummy? ? " (dummy)>" : ">")
    s.force_encoding(Encoding::US_ASCII)
  end
  def ==(o); o.is_a?(Encoding) && o.name == @name; end
  # ASCII-compatible = one byte per ASCII char, mapping to itself.  The UTF-16 /
  # UTF-32 families (including the explicit-endian variants), UTF-7 and the
  # stateful ISO-2022 / CP502xx encodings are not.
  def ascii_compatible?
    ac = @__ac   # computed once per Encoding: ActionView asks on every buffer append (13 a request)
    return ac unless ac.nil?
    n = @name.upcase
    @__ac = !(n.start_with?("UTF-16") || n.start_with?("UTF-32") || n == "UTF-7" ||
              n.start_with?("ISO-2022") || n.start_with?("CP502") || n == "IBM037")   # IBM037: EBCDIC
  end
  def dummy?
    n = @name.upcase
    n == "UTF-16" || n == "UTF-32" || n == "UTF-7" || n.start_with?("ISO-2022") || n.start_with?("CP502") || n == "IBM037"
  end
  UTF_8 = Encoding.new("UTF-8")
  US_ASCII = Encoding.new("US-ASCII")
  ASCII = US_ASCII
  ASCII_8BIT = Encoding.new("ASCII-8BIT")
  BINARY = ASCII_8BIT
  UTF_16 = Encoding.new("UTF-16")
  UTF_32 = Encoding.new("UTF-32")
  UTF_16LE = Encoding.new("UTF-16LE")
  UTF_32LE = Encoding.new("UTF-32LE")
  UTF_7 = Encoding.new("UTF-7")
  CESU_8 = Encoding.new("CESU-8")
  SHIFT_JIS = Encoding.new("Shift_JIS")
  Shift_JIS = SHIFT_JIS                    # CRuby's actual constant name (mixed case)
  Windows_31J = Encoding.new("Windows-31J")
  EUC_JP = Encoding.new("EUC-JP")
  ISO_2022_JP = Encoding.new("ISO-2022-JP")
  CP50221 = Encoding.new("CP50221")
  ISO_8859_1 = Encoding.new("ISO-8859-1")
  Windows_1252 = Encoding.new("Windows-1252")
  KOI8_U = Encoding.new("KOI8-U"); KOI8_R = Encoding.new("KOI8-R")
  UTF_16BE = Encoding.new("UTF-16BE"); UTF_16LE = Encoding.new("UTF-16LE")
  UTF_32BE = Encoding.new("UTF-32BE"); UTF_32LE = Encoding.new("UTF-32LE")
  EUC_KR = Encoding.new("EUC-KR"); GB18030 = Encoding.new("GB18030"); Big5 = Encoding.new("Big5")
  Emacs_Mule = Encoding.new("Emacs-Mule"); EmacsMule = Emacs_Mule
  ISO_8859_2 = Encoding.new("ISO-8859-2"); ISO_8859_15 = Encoding.new("ISO-8859-15")
  # Every Encoding constant CRuby defines.  koruby models UTF-8 / US-ASCII /
  # ASCII-8BIT for real; the rest exist so specs that merely name them (and
  # #name / #ascii_compatible? / #dummy? on them) resolve.
  ASCII_8BIT = Encoding.new("ASCII-8BIT") unless const_defined?(:ASCII_8BIT, false)
  BINARY = ASCII_8BIT unless const_defined?(:BINARY, false)
  BIG5 = Encoding.new("Big5") unless const_defined?(:BIG5, false)
  Big5 = BIG5 unless const_defined?(:Big5, false)
  BIG5_HKSCS = Encoding.new("Big5-HKSCS") unless const_defined?(:BIG5_HKSCS, false)
  BIG5_HKSCS_2008 = BIG5_HKSCS unless const_defined?(:BIG5_HKSCS_2008, false)
  Big5_HKSCS = BIG5_HKSCS unless const_defined?(:Big5_HKSCS, false)
  Big5_HKSCS_2008 = BIG5_HKSCS unless const_defined?(:Big5_HKSCS_2008, false)
  BIG5_UAO = Encoding.new("Big5-UAO") unless const_defined?(:BIG5_UAO, false)
  Big5_UAO = BIG5_UAO unless const_defined?(:Big5_UAO, false)
  CESU_8 = Encoding.new("CESU-8") unless const_defined?(:CESU_8, false)
  CP50220 = Encoding.new("CP50220") unless const_defined?(:CP50220, false)
  CP50221 = Encoding.new("CP50221") unless const_defined?(:CP50221, false)
  CP51932 = Encoding.new("CP51932") unless const_defined?(:CP51932, false)
  CP850 = Encoding.new("CP850") unless const_defined?(:CP850, false)
  IBM850 = CP850 unless const_defined?(:IBM850, false)
  CP852 = Encoding.new("CP852") unless const_defined?(:CP852, false)
  CP855 = Encoding.new("CP855") unless const_defined?(:CP855, false)
  CP949 = Encoding.new("CP949") unless const_defined?(:CP949, false)
  CP950 = Encoding.new("CP950") unless const_defined?(:CP950, false)
  CP951 = Encoding.new("CP951") unless const_defined?(:CP951, false)
  EUC_JISX0213 = Encoding.new("EUC-JIS-2004") unless const_defined?(:EUC_JISX0213, false)
  EUC_JIS_2004 = EUC_JISX0213 unless const_defined?(:EUC_JIS_2004, false)
  EUCJP = Encoding.new("EUC-JP") unless const_defined?(:EUCJP, false)
  EUC_JP = EUCJP unless const_defined?(:EUC_JP, false)
  EucJP = EUCJP unless const_defined?(:EucJP, false)
  EUCKR = Encoding.new("EUC-KR") unless const_defined?(:EUCKR, false)
  EUC_KR = EUCKR unless const_defined?(:EUC_KR, false)
  EucKR = EUCKR unless const_defined?(:EucKR, false)
  EUCTW = Encoding.new("EUC-TW") unless const_defined?(:EUCTW, false)
  EUC_TW = EUCTW unless const_defined?(:EUC_TW, false)
  EucTW = EUCTW unless const_defined?(:EucTW, false)
  EMACS_MULE = Encoding.new("Emacs-Mule") unless const_defined?(:EMACS_MULE, false)
  Emacs_Mule = EMACS_MULE unless const_defined?(:Emacs_Mule, false)
  GB12345 = Encoding.new("GB12345") unless const_defined?(:GB12345, false)
  GB18030 = Encoding.new("GB18030") unless const_defined?(:GB18030, false)
  GB1988 = Encoding.new("GB1988") unless const_defined?(:GB1988, false)
  EUCCN = Encoding.new("GB2312") unless const_defined?(:EUCCN, false)
  EUC_CN = EUCCN unless const_defined?(:EUC_CN, false)
  EucCN = EUCCN unless const_defined?(:EucCN, false)
  GB2312 = EUCCN unless const_defined?(:GB2312, false)
  CP936 = Encoding.new("GBK") unless const_defined?(:CP936, false)
  GBK = CP936 unless const_defined?(:GBK, false)
  EBCDIC_CP_US = Encoding.new("IBM037") unless const_defined?(:EBCDIC_CP_US, false)
  IBM037 = EBCDIC_CP_US unless const_defined?(:IBM037, false)
  CP437 = Encoding.new("IBM437") unless const_defined?(:CP437, false)
  IBM437 = CP437 unless const_defined?(:IBM437, false)
  CP720 = Encoding.new("IBM720") unless const_defined?(:CP720, false)
  IBM720 = CP720 unless const_defined?(:IBM720, false)
  CP737 = Encoding.new("IBM737") unless const_defined?(:CP737, false)
  IBM737 = CP737 unless const_defined?(:IBM737, false)
  CP775 = Encoding.new("IBM775") unless const_defined?(:CP775, false)
  IBM775 = CP775 unless const_defined?(:IBM775, false)
  IBM852 = Encoding.new("IBM852") unless const_defined?(:IBM852, false)
  IBM855 = Encoding.new("IBM855") unless const_defined?(:IBM855, false)
  CP857 = Encoding.new("IBM857") unless const_defined?(:CP857, false)
  IBM857 = CP857 unless const_defined?(:IBM857, false)
  CP860 = Encoding.new("IBM860") unless const_defined?(:CP860, false)
  IBM860 = CP860 unless const_defined?(:IBM860, false)
  CP861 = Encoding.new("IBM861") unless const_defined?(:CP861, false)
  IBM861 = CP861 unless const_defined?(:IBM861, false)
  CP862 = Encoding.new("IBM862") unless const_defined?(:CP862, false)
  IBM862 = CP862 unless const_defined?(:IBM862, false)
  CP863 = Encoding.new("IBM863") unless const_defined?(:CP863, false)
  IBM863 = CP863 unless const_defined?(:IBM863, false)
  CP864 = Encoding.new("IBM864") unless const_defined?(:CP864, false)
  IBM864 = CP864 unless const_defined?(:IBM864, false)
  CP865 = Encoding.new("IBM865") unless const_defined?(:CP865, false)
  IBM865 = CP865 unless const_defined?(:IBM865, false)
  CP866 = Encoding.new("IBM866") unless const_defined?(:CP866, false)
  IBM866 = CP866 unless const_defined?(:IBM866, false)
  CP869 = Encoding.new("IBM869") unless const_defined?(:CP869, false)
  IBM869 = CP869 unless const_defined?(:IBM869, false)
  ISO2022_JP = Encoding.new("ISO-2022-JP") unless const_defined?(:ISO2022_JP, false)
  ISO_2022_JP = ISO2022_JP unless const_defined?(:ISO_2022_JP, false)
  ISO2022_JP2 = Encoding.new("ISO-2022-JP-2") unless const_defined?(:ISO2022_JP2, false)
  ISO_2022_JP_2 = ISO2022_JP2 unless const_defined?(:ISO_2022_JP_2, false)
  ISO_2022_JP_KDDI = Encoding.new("ISO-2022-JP-KDDI") unless const_defined?(:ISO_2022_JP_KDDI, false)
  ISO8859_1 = Encoding.new("ISO-8859-1") unless const_defined?(:ISO8859_1, false)
  ISO_8859_1 = ISO8859_1 unless const_defined?(:ISO_8859_1, false)
  ISO8859_10 = Encoding.new("ISO-8859-10") unless const_defined?(:ISO8859_10, false)
  ISO_8859_10 = ISO8859_10 unless const_defined?(:ISO_8859_10, false)
  ISO8859_11 = Encoding.new("ISO-8859-11") unless const_defined?(:ISO8859_11, false)
  ISO_8859_11 = ISO8859_11 unless const_defined?(:ISO_8859_11, false)
  ISO8859_13 = Encoding.new("ISO-8859-13") unless const_defined?(:ISO8859_13, false)
  ISO_8859_13 = ISO8859_13 unless const_defined?(:ISO_8859_13, false)
  ISO8859_14 = Encoding.new("ISO-8859-14") unless const_defined?(:ISO8859_14, false)
  ISO_8859_14 = ISO8859_14 unless const_defined?(:ISO_8859_14, false)
  ISO8859_15 = Encoding.new("ISO-8859-15") unless const_defined?(:ISO8859_15, false)
  ISO_8859_15 = ISO8859_15 unless const_defined?(:ISO_8859_15, false)
  ISO8859_16 = Encoding.new("ISO-8859-16") unless const_defined?(:ISO8859_16, false)
  ISO_8859_16 = ISO8859_16 unless const_defined?(:ISO_8859_16, false)
  ISO8859_2 = Encoding.new("ISO-8859-2") unless const_defined?(:ISO8859_2, false)
  ISO_8859_2 = ISO8859_2 unless const_defined?(:ISO_8859_2, false)
  ISO8859_3 = Encoding.new("ISO-8859-3") unless const_defined?(:ISO8859_3, false)
  ISO_8859_3 = ISO8859_3 unless const_defined?(:ISO_8859_3, false)
  ISO8859_4 = Encoding.new("ISO-8859-4") unless const_defined?(:ISO8859_4, false)
  ISO_8859_4 = ISO8859_4 unless const_defined?(:ISO_8859_4, false)
  ISO8859_5 = Encoding.new("ISO-8859-5") unless const_defined?(:ISO8859_5, false)
  ISO_8859_5 = ISO8859_5 unless const_defined?(:ISO_8859_5, false)
  ISO8859_6 = Encoding.new("ISO-8859-6") unless const_defined?(:ISO8859_6, false)
  ISO_8859_6 = ISO8859_6 unless const_defined?(:ISO_8859_6, false)
  ISO8859_7 = Encoding.new("ISO-8859-7") unless const_defined?(:ISO8859_7, false)
  ISO_8859_7 = ISO8859_7 unless const_defined?(:ISO_8859_7, false)
  ISO8859_8 = Encoding.new("ISO-8859-8") unless const_defined?(:ISO8859_8, false)
  ISO_8859_8 = ISO8859_8 unless const_defined?(:ISO_8859_8, false)
  ISO8859_9 = Encoding.new("ISO-8859-9") unless const_defined?(:ISO8859_9, false)
  ISO_8859_9 = ISO8859_9 unless const_defined?(:ISO_8859_9, false)
  CP878 = Encoding.new("KOI8-R") unless const_defined?(:CP878, false)
  KOI8_R = CP878 unless const_defined?(:KOI8_R, false)
  KOI8_U = Encoding.new("KOI8-U") unless const_defined?(:KOI8_U, false)
  MACJAPAN = Encoding.new("MacJapanese") unless const_defined?(:MACJAPAN, false)
  MACJAPANESE = MACJAPAN unless const_defined?(:MACJAPANESE, false)
  MacJapan = MACJAPAN unless const_defined?(:MacJapan, false)
  MacJapanese = MACJAPAN unless const_defined?(:MacJapanese, false)
  SJIS_DOCOMO = Encoding.new("SJIS-DoCoMo") unless const_defined?(:SJIS_DOCOMO, false)
  SJIS_DoCoMo = SJIS_DOCOMO unless const_defined?(:SJIS_DoCoMo, false)
  SJIS_KDDI = Encoding.new("SJIS-KDDI") unless const_defined?(:SJIS_KDDI, false)
  SJIS_SOFTBANK = Encoding.new("SJIS-SoftBank") unless const_defined?(:SJIS_SOFTBANK, false)
  SJIS_SoftBank = SJIS_SOFTBANK unless const_defined?(:SJIS_SoftBank, false)
  SHIFT_JIS = Encoding.new("Shift_JIS") unless const_defined?(:SHIFT_JIS, false)
  Shift_JIS = SHIFT_JIS unless const_defined?(:Shift_JIS, false)
  TIS_620 = Encoding.new("TIS-620") unless const_defined?(:TIS_620, false)
  ANSI_X3_4_1968 = Encoding.new("US-ASCII") unless const_defined?(:ANSI_X3_4_1968, false)
  ASCII = ANSI_X3_4_1968 unless const_defined?(:ASCII, false)
  US_ASCII = ANSI_X3_4_1968 unless const_defined?(:US_ASCII, false)
  UTF_16 = Encoding.new("UTF-16") unless const_defined?(:UTF_16, false)
  UCS_2BE = Encoding.new("UTF-16BE") unless const_defined?(:UCS_2BE, false)
  UTF_16BE = UCS_2BE unless const_defined?(:UTF_16BE, false)
  UTF_16LE = Encoding.new("UTF-16LE") unless const_defined?(:UTF_16LE, false)
  UTF_32 = Encoding.new("UTF-32") unless const_defined?(:UTF_32, false)
  UCS_4BE = Encoding.new("UTF-32BE") unless const_defined?(:UCS_4BE, false)
  UTF_32BE = UCS_4BE unless const_defined?(:UTF_32BE, false)
  UCS_4LE = Encoding.new("UTF-32LE") unless const_defined?(:UCS_4LE, false)
  UTF_32LE = UCS_4LE unless const_defined?(:UTF_32LE, false)
  CP65000 = Encoding.new("UTF-7") unless const_defined?(:CP65000, false)
  UTF_7 = CP65000 unless const_defined?(:UTF_7, false)
  CP65001 = Encoding.new("UTF-8") unless const_defined?(:CP65001, false)
  UTF_8 = CP65001 unless const_defined?(:UTF_8, false)
  UTF8_DOCOMO = Encoding.new("UTF8-DoCoMo") unless const_defined?(:UTF8_DOCOMO, false)
  UTF8_DoCoMo = UTF8_DOCOMO unless const_defined?(:UTF8_DoCoMo, false)
  UTF8_KDDI = Encoding.new("UTF8-KDDI") unless const_defined?(:UTF8_KDDI, false)
  UTF8_MAC = Encoding.new("UTF8-MAC") unless const_defined?(:UTF8_MAC, false)
  UTF_8_HFS = UTF8_MAC unless const_defined?(:UTF_8_HFS, false)
  UTF_8_MAC = UTF8_MAC unless const_defined?(:UTF_8_MAC, false)
  UTF8_SOFTBANK = Encoding.new("UTF8-SoftBank") unless const_defined?(:UTF8_SOFTBANK, false)
  UTF8_SoftBank = UTF8_SOFTBANK unless const_defined?(:UTF8_SoftBank, false)
  CP1250 = Encoding.new("Windows-1250") unless const_defined?(:CP1250, false)
  WINDOWS_1250 = CP1250 unless const_defined?(:WINDOWS_1250, false)
  Windows_1250 = CP1250 unless const_defined?(:Windows_1250, false)
  CP1251 = Encoding.new("Windows-1251") unless const_defined?(:CP1251, false)
  WINDOWS_1251 = CP1251 unless const_defined?(:WINDOWS_1251, false)
  Windows_1251 = CP1251 unless const_defined?(:Windows_1251, false)
  CP1252 = Encoding.new("Windows-1252") unless const_defined?(:CP1252, false)
  WINDOWS_1252 = CP1252 unless const_defined?(:WINDOWS_1252, false)
  Windows_1252 = CP1252 unless const_defined?(:Windows_1252, false)
  CP1253 = Encoding.new("Windows-1253") unless const_defined?(:CP1253, false)
  WINDOWS_1253 = CP1253 unless const_defined?(:WINDOWS_1253, false)
  Windows_1253 = CP1253 unless const_defined?(:Windows_1253, false)
  CP1254 = Encoding.new("Windows-1254") unless const_defined?(:CP1254, false)
  WINDOWS_1254 = CP1254 unless const_defined?(:WINDOWS_1254, false)
  Windows_1254 = CP1254 unless const_defined?(:Windows_1254, false)
  CP1255 = Encoding.new("Windows-1255") unless const_defined?(:CP1255, false)
  WINDOWS_1255 = CP1255 unless const_defined?(:WINDOWS_1255, false)
  Windows_1255 = CP1255 unless const_defined?(:Windows_1255, false)
  CP1256 = Encoding.new("Windows-1256") unless const_defined?(:CP1256, false)
  WINDOWS_1256 = CP1256 unless const_defined?(:WINDOWS_1256, false)
  Windows_1256 = CP1256 unless const_defined?(:Windows_1256, false)
  CP1257 = Encoding.new("Windows-1257") unless const_defined?(:CP1257, false)
  WINDOWS_1257 = CP1257 unless const_defined?(:WINDOWS_1257, false)
  Windows_1257 = CP1257 unless const_defined?(:Windows_1257, false)
  CP1258 = Encoding.new("Windows-1258") unless const_defined?(:CP1258, false)
  WINDOWS_1258 = CP1258 unless const_defined?(:WINDOWS_1258, false)
  Windows_1258 = CP1258 unless const_defined?(:Windows_1258, false)
  CP932 = Encoding.new("Windows-31J") unless const_defined?(:CP932, false)
  CSWINDOWS31J = CP932 unless const_defined?(:CSWINDOWS31J, false)
  CsWindows31J = CP932 unless const_defined?(:CsWindows31J, false)
  PCK = CP932 unless const_defined?(:PCK, false)
  SJIS = CP932 unless const_defined?(:SJIS, false)
  WINDOWS_31J = CP932 unless const_defined?(:WINDOWS_31J, false)
  Windows_31J = CP932 unless const_defined?(:Windows_31J, false)
  CP874 = Encoding.new("Windows-874") unless const_defined?(:CP874, false)
  WINDOWS_874 = CP874 unless const_defined?(:WINDOWS_874, false)
  Windows_874 = CP874 unless const_defined?(:Windows_874, false)
  EUCJP_MS = Encoding.new("eucJP-ms") unless const_defined?(:EUCJP_MS, false)
  EUC_JP_MS = EUCJP_MS unless const_defined?(:EUC_JP_MS, false)
  EucJP_ms = EUCJP_MS unless const_defined?(:EucJP_ms, false)
  MACCENTEURO = Encoding.new("macCentEuro") unless const_defined?(:MACCENTEURO, false)
  MacCentEuro = MACCENTEURO unless const_defined?(:MacCentEuro, false)
  MACCROATIAN = Encoding.new("macCroatian") unless const_defined?(:MACCROATIAN, false)
  MacCroatian = MACCROATIAN unless const_defined?(:MacCroatian, false)
  MACCYRILLIC = Encoding.new("macCyrillic") unless const_defined?(:MACCYRILLIC, false)
  MacCyrillic = MACCYRILLIC unless const_defined?(:MacCyrillic, false)
  MACGREEK = Encoding.new("macGreek") unless const_defined?(:MACGREEK, false)
  MacGreek = MACGREEK unless const_defined?(:MacGreek, false)
  MACICELAND = Encoding.new("macIceland") unless const_defined?(:MACICELAND, false)
  MacIceland = MACICELAND unless const_defined?(:MacIceland, false)
  MACROMAN = Encoding.new("macRoman") unless const_defined?(:MACROMAN, false)
  MacRoman = MACROMAN unless const_defined?(:MacRoman, false)
  MACROMANIA = Encoding.new("macRomania") unless const_defined?(:MACROMANIA, false)
  MacRomania = MACROMANIA unless const_defined?(:MacRomania, false)
  MACTHAI = Encoding.new("macThai") unless const_defined?(:MACTHAI, false)
  MacThai = MACTHAI unless const_defined?(:MacThai, false)
  MACTURKISH = Encoding.new("macTurkish") unless const_defined?(:MACTURKISH, false)
  MacTurkish = MACTURKISH unless const_defined?(:MacTurkish, false)
  MACUKRAINE = Encoding.new("macUkraine") unless const_defined?(:MACUKRAINE, false)
  MacUkraine = MACUKRAINE unless const_defined?(:MacUkraine, false)
  STATELESS_ISO_2022_JP = Encoding.new("stateless-ISO-2022-JP") unless const_defined?(:STATELESS_ISO_2022_JP, false)
  Stateless_ISO_2022_JP = STATELESS_ISO_2022_JP unless const_defined?(:Stateless_ISO_2022_JP, false)
  STATELESS_ISO_2022_JP_KDDI = Encoding.new("stateless-ISO-2022-JP-KDDI") unless const_defined?(:STATELESS_ISO_2022_JP_KDDI, false)
  Stateless_ISO_2022_JP_KDDI = STATELESS_ISO_2022_JP_KDDI unless const_defined?(:Stateless_ISO_2022_JP_KDDI, false)
  @@__default_external = @@__locale = UTF_8
  @@__default_internal = nil
  def self.default_external; @@__default_external; end
  # Both setters take an Encoding, a String, or anything with #to_str; anything
  # else is a TypeError, and default_external may not be nil (CRuby).
  def self.__to_enc(v, what)
    return v if v.is_a?(Encoding)
    return find(v) if v.is_a?(String)
    unless v.respond_to?(:to_str)
      raise TypeError, "no implicit conversion of #{v.nil? ? 'nil' : v.class} into String"
    end
    n = v.to_str
    raise TypeError, "no implicit conversion of #{v.class} into String" unless n.is_a?(String)
    find(n)
  end
  def self.default_external=(e)
    raise ArgumentError, "default external cannot be nil" if e.nil?
    # the C side mirrors it: #inspect escapes a string whose encoding is not this
    __enc_sync__(@@__locale, @@__default_internal, @@__default_external = __to_enc(e, :external))
  end
  def self.default_internal; @@__default_internal; end
  def self.default_internal=(e); __enc_sync__(@@__locale, @@__default_internal = (e.nil? ? nil : __to_enc(e, :internal)), @@__default_external); end
  # Encoding.find(name) → the Encoding constant whose #name matches (case-folded),
  # else a fresh Encoding of that name (used by String#encoding for "other").
  @@__find_exact = {}   # name String as given (frozen) → Encoding, filled by find's memo hits
  def self.find(name)
    if String === name && (hit = @@__find_exact[name])   # a name found before, as written (not the special ones)
      return hit
    end
    # CRuby takes an Encoding, a String, or anything with #to_str — a Symbol is
    # a TypeError, not a name.
    n = if name.is_a?(Encoding) then name.name
        elsif name.is_a?(String) then name
        elsif name.respond_to?(:to_str) then String.try_convert(name) || name.to_str
        else raise TypeError, "no implicit conversion of #{name.class} into String"
        end
    raise ArgumentError, "invalid encoding name (non ASCII)" unless n.encoding.ascii_compatible?
    return default_external if n == 'external' || n == 'filesystem'
    return @@__locale if n == 'locale'   # fixed at startup; default_external= must not move it
    return default_internal if n == 'internal'
    key = n.upcase
    hit = (@@__find_memo ||= {})[key]   # scanning every alias and constant per call was hot (rspec)
    return @@__find_exact[n.frozen? ? n : n.dup.freeze] = hit if hit
    # Resolve an alias first, so find("BINARY") is Encoding::ASCII_8BIT itself
    # rather than a fresh Encoding that merely prints the same.
    aliases.each { |a, canon| (n = canon; break) if a.upcase == key }
    constants.each do |cn|
      e = const_get(cn)
      return @@__find_memo[key] = e if e.is_a?(Encoding) && (e.name == n || e.name.upcase == n.upcase)
    end
    raise ArgumentError, "unknown encoding name - #{n}"
  end
  # Like find, but nil instead of raising (encode turns a miss into
  # ConverterNotFoundError, which is a different exception class).
  def self.__find_or_nil(name)
    find(name)
  rescue ArgumentError
    nil
  end
  # Alias → canonical encoding name.
  def self.aliases
    { '646'                  => 'US-ASCII', 'ANSI_X3.4-1968'       => 'US-ASCII', 'ASCII'                => 'US-ASCII',
      'BINARY'               => 'ASCII-8BIT', 'Big5-HKSCS:2008'      => 'Big5-HKSCS', 'CP1250'               => 'Windows-1250',
      'CP1251'               => 'Windows-1251', 'CP1252'               => 'Windows-1252', 'CP1253'               => 'Windows-1253',
      'CP1254'               => 'Windows-1254', 'CP1255'               => 'Windows-1255', 'CP1256'               => 'Windows-1256',
      'CP1257'               => 'Windows-1257', 'CP1258'               => 'Windows-1258', 'CP437'                => 'IBM437',
      'CP65000'              => 'UTF-7', 'CP65001'              => 'UTF-8', 'CP720'                => 'IBM720',
      'CP737'                => 'IBM737', 'CP775'                => 'IBM775', 'CP857'                => 'IBM857',
      'CP860'                => 'IBM860', 'CP861'                => 'IBM861', 'CP862'                => 'IBM862',
      'CP863'                => 'IBM863', 'CP864'                => 'IBM864', 'CP865'                => 'IBM865',
      'CP866'                => 'IBM866', 'CP869'                => 'IBM869', 'CP874'                => 'Windows-874',
      'CP878'                => 'KOI8-R', 'CP932'                => 'Windows-31J', 'CP936'                => 'GBK',
      'EUC-CN'               => 'GB2312', 'EUC-JISX0213'         => 'EUC-JIS-2004', 'IBM850'               => 'CP850',
      'ISO2022-JP'           => 'ISO-2022-JP', 'ISO2022-JP2'          => 'ISO-2022-JP-2', 'ISO8859-1'            => 'ISO-8859-1',
      'ISO8859-10'           => 'ISO-8859-10', 'ISO8859-11'           => 'ISO-8859-11', 'ISO8859-13'           => 'ISO-8859-13',
      'ISO8859-14'           => 'ISO-8859-14', 'ISO8859-15'           => 'ISO-8859-15', 'ISO8859-16'           => 'ISO-8859-16',
      'ISO8859-2'            => 'ISO-8859-2', 'ISO8859-3'            => 'ISO-8859-3', 'ISO8859-4'            => 'ISO-8859-4',
      'ISO8859-5'            => 'ISO-8859-5', 'ISO8859-6'            => 'ISO-8859-6', 'ISO8859-7'            => 'ISO-8859-7',
      'ISO8859-8'            => 'ISO-8859-8', 'ISO8859-9'            => 'ISO-8859-9', 'MacJapan'             => 'MacJapanese',
      'PCK'                  => 'Windows-31J', 'SJIS'                 => 'Windows-31J', 'UCS-2BE'              => 'UTF-16BE',
      'UCS-4BE'              => 'UTF-32BE', 'UCS-4LE'              => 'UTF-32LE', 'UTF-8-HFS'            => 'UTF8-MAC',
      'UTF-8-MAC'            => 'UTF8-MAC', 'csWindows31J'         => 'Windows-31J', 'ebcdic-cp-us'         => 'IBM037',
      'euc-jp-ms'            => 'eucJP-ms', 'eucCN'                => 'GB2312', 'eucJP'                => 'EUC-JP',
      'eucKR'                => 'EUC-KR', 'eucTW'                => 'EUC-TW',
      'external' => default_external.name, 'locale' => default_external.name,
      'filesystem' => default_external.name }
  end
  def self.list
    r = []; constants.each { |cn| e = const_get(cn); r << e if e.is_a?(Encoding) && !r.include?(e) }; r
  end
  def self.name_list; list.map(&:name) + aliases.keys; end
  # The charmap of the process locale (nl_langinfo(CODESET)), fixed at startup
  # like setlocale(): "C"/"POSIX" is ANSI_X3.4-1968 on glibc, "xx_XX.UTF-8" is
  # UTF-8, anything else falls back to the default external encoding's name.
  LOCALE_CHARMAP__ = begin
    loc = ENV["LC_ALL"]
    loc = ENV["LC_CTYPE"] if loc.nil? || loc.empty?
    loc = ENV["LANG"] if loc.nil? || loc.empty?
    if loc.nil? || loc.empty? || loc == "C" || loc == "POSIX" then "ANSI_X3.4-1968"
    elsif loc.match?(/\.(utf-?8)\z/i) then "UTF-8"   # match?: no $~ left in the main frame
    else nil
    end
  end
  private_constant :LOCALE_CHARMAP__
  # CRuby fixes Encoding.find('locale') at startup: default_external= must not
  # move it, and every string that crosses the OS boundary carries it.
  __enc_sync__(@@__locale = (LOCALE_CHARMAP__ == "ANSI_X3.4-1968" ? US_ASCII : UTF_8), @@__default_internal, @@__default_external)
  def self.locale_charmap; LOCALE_CHARMAP__ || default_external.name; end
  # This encoding's canonical name plus any aliases pointing to it.
  # This encoding's canonical name plus every alias pointing to it (CRuby lists
  # the "external"/"locale"/"filesystem" pseudo-names too, on whichever encoding
  # they currently resolve to).
  def names
    r = [@name]
    Encoding.aliases.each { |a, canon| r << a if canon == @name && !r.include?(a) }
    r
  end
  # Encoding.compatible?(obj1, obj2) → the encoding two objects can share, else nil.
  # Follows CRuby's rb_enc_compatible for ASCII-compatible encodings: same encoding
  # wins; otherwise an ASCII-only operand yields to the other's encoding.
  def self.compatible?(a, b)
    ea = a.is_a?(Encoding) ? a : (a.respond_to?(:encoding) ? a.encoding : nil)
    eb = b.is_a?(Encoding) ? b : (b.respond_to?(:encoding) ? b.encoding : nil)
    return nil if ea.nil? || eb.nil?
    return ea if ea == eb
    sa = a.is_a?(String) ? a : (a.is_a?(Symbol) ? a.to_s : nil)
    sb = b.is_a?(String) ? b : (b.is_a?(Symbol) ? b.to_s : nil)
    # An empty operand is decided before the ASCII-compatibility gate, as in
    # rb_enc_compatible: it carries no bytes that could conflict.
    return ea if sb && sb.empty?
    return ((ea.ascii_compatible? && sb.ascii_only?) ? ea : eb) if sa && sb && sa.empty?
    # Anything else needs both sides to be ASCII-compatible.
    return nil unless ea.ascii_compatible? && eb.ascii_compatible?
    # A content-less operand (Regexp, Encoding) tagged US-ASCII yields to the other.
    return ea if sb.nil? && eb == US_ASCII
    return eb if sa.nil? && ea == US_ASCII
    # enc_compatible_latter swaps the operands so a String comes first but keeps
    # enc1/enc2 in place, so the answer depends on argument order (CRuby quirk).
    sa, sb = sb, sa if sa.nil?
    return nil if sa.nil?
    a1 = sa.ascii_only?
    if sb
      b1 = sb.ascii_only?
      if a1 != b1
        return eb if a1
        return ea if b1
      end
      return ea if b1
    end
    a1 ? eb : nil
  end
end
class Encoding
  # 実際の transcoding は未実装だが、フラグ定数は CRuby と同じ値を持たせて
  # おく (ライブラリが Encoding::Converter::UNDEF_REPLACE 等を参照するだけの
  # ケースが通る)。
  class Converter
    INVALID_MASK                = 0x0f
    INVALID_REPLACE             = 0x02
    UNDEF_MASK                  = 0xf0
    UNDEF_REPLACE               = 0x20
    UNDEF_HEX_CHARREF           = 0x30
    PARTIAL_INPUT               = 0x20000
    AFTER_OUTPUT                = 0x40000
    UNIVERSAL_NEWLINE_DECORATOR = 0x100
    CRLF_NEWLINE_DECORATOR      = 0x1000
    CR_NEWLINE_DECORATOR        = 0x2000
    LF_NEWLINE_DECORATOR        = 0x4000
    XML_TEXT_DECORATOR          = 0x8000
    XML_ATTR_CONTENT_DECORATOR  = 0x10000
    XML_ATTR_QUOTE_DECORATOR    = 0x100000

    attr_reader :source_encoding, :destination_encoding, :replacement

    def self.__encname(v, what)
      return v.name if v.is_a?(Encoding)
      return v if v.is_a?(String)
      raise TypeError, "no implicit conversion of #{v.class} into String" unless v.respond_to?(:to_str)
      n = v.to_str
      raise TypeError, "no implicit conversion of #{v.class} into String" unless n.is_a?(String)
      n
    end

    def initialize(src, dst, opts = 0)
      sname = Converter.__encname(src, :source)
      dname = Converter.__encname(dst, :destination)
      senc = Encoding.__find_or_nil(sname)
      denc = Encoding.__find_or_nil(dname)
      if senc.nil? || denc.nil? || senc == denc || !__transcodable?(sname) || !__transcodable?(dname)
        raise Encoding::ConverterNotFoundError, "code converter not found (#{sname} to #{dname})"
      end
      @source_encoding = senc
      @destination_encoding = denc
      @src_name = senc.name
      @dst_name = denc.name
      @flags = 0
      @crlf = false
      repl = nil
      if opts.is_a?(Hash)
        @flags |= 1 if (opts[:invalid] == :replace) || opts[:invalid_replace]
        @flags |= 2 if (opts[:undef] == :replace) || opts[:undef_replace]
        @crlf = !!opts[:crlf_newline]
        repl = opts[:replace]
      elsif opts.is_a?(Integer)
        @flags |= 1 if (opts & INVALID_MASK) == INVALID_REPLACE
        @flags |= 2 if (opts & UNDEF_MASK) == UNDEF_REPLACE
        @crlf = (opts & CRLF_NEWLINE_DECORATOR) != 0
      end
      # a stateful ISO-2022-JP target stays shifted across calls; #finish resets it
      @jis = @dst_name == "ISO-2022-JP"
      @jis_x0208 = false
      if repl.nil?
        @replacement = @dst_name == "UTF-8" ? "\u{fffd}".dup.force_encoding("UTF-8") : "?".dup.force_encoding("US-ASCII")
      else
        raise TypeError, "no implicit conversion of #{repl.class} into String" unless repl.respond_to?(:to_str)
        r = repl.to_str
        raise TypeError, "no implicit conversion of #{repl.class} into String" unless r.is_a?(String)
        @replacement = r
      end
      @pending = +""
      @finished = false
      @errinfo = [:source_buffer_empty, nil, nil, nil, nil]
      @last_error = nil
    end

    def replacement=(v)
      raise TypeError, "no implicit conversion of #{v.class} into String" unless v.respond_to?(:to_str)
      r = v.to_str
      raise TypeError, "no implicit conversion of #{v.class} into String" unless r.is_a?(String)
      # CRuby stores the replacement already converted into the destination
      # encoding, so a character that encoding cannot show raises here — and the
      # old replacement is left in place.
      @replacement = (r.encoding == @destination_encoding) ? r : r.encode(@destination_encoding)
    end

    def inspect = "#<Encoding::Converter: #{@src_name} to #{@dst_name}>"
    def ==(o) = o.is_a?(Converter) && o.source_encoding == @source_encoding && o.destination_encoding == @destination_encoding
    def primitive_errinfo = @errinfo
    def last_error = @last_error
    # Encodings CRuby ships no transcoder for (measured against ruby 4.0): no
    # conversion path reaches them, in either direction.
    NO_TRANSCODER__ = ["EUC-TW", "Emacs-Mule", "GB1988", "ISO-2022-JP-2", "MacJapanese",
                       "UTF-7", "Windows-1258", "macCentEuro", "macThai"].freeze
    # CRuby routes every conversion through UTF-8 unless one side already is it
    # (the direct legacy-to-legacy transcoders it also ships are not modelled).
    def self.__convpath_pairs(s, d)
      if s == d || NO_TRANSCODER__.include?(s.name) || NO_TRANSCODER__.include?(d.name)
        raise Encoding::ConverterNotFoundError, "code converter not found (#{s.name} to #{d.name})"
      end
      return [[s, d]] if s == Encoding::UTF_8 || d == Encoding::UTF_8
      [[s, Encoding::UTF_8], [Encoding::UTF_8, d]]
    end
    def convpath
      path = Converter.__convpath_pairs(@source_encoding, @destination_encoding)
      @crlf ? path + ["crlf_newline"] : path
    end
    def self.search_convpath(src, dst, opts = nil)
      path = __convpath_pairs(Encoding.find(__encname(src, :source)),
                              Encoding.find(__encname(dst, :destination)))
      (opts.is_a?(Hash) && opts[:crlf_newline]) ? path + ["crlf_newline"] : path
    end
    def self.asciicompat_encoding(enc)
      e = enc.is_a?(Encoding) ? enc : Encoding.__find_or_nil(__encname(enc, :source))
      return nil if e.nil?
      return nil if e.ascii_compatible?
      # the stateful ISO-2022 family has a stateless ASCII-compatible twin
      e.name.start_with?("ISO-2022") ? Encoding.find("stateless-#{e.name}") : Encoding::UTF_8
    end

    # The replacement the primitive inserts has to already be in the target
    # encoding (it is spliced into the byte stream verbatim).
    def __repl_bytes
      return @replacement if @replacement.encoding.name.casecmp(@dst_name) == 0
      r = __transcode(@replacement, @replacement.encoding.name, @dst_name, 0, "")
      r.is_a?(String) ? r : "?"
    end
    private :__repl_bytes

    # __transcode flags plus the ISO-2022-JP shift state carried between calls
    def __tflags
      return @flags unless @jis
      @jis_x0208 ? (@flags | 24) : (@flags | 16)
    end
    def __jis_track(out)
      return unless @jis
      a = out.b.rindex("\e$B"); r = out.b.rindex("\e(B")
      @jis_x0208 = a > (r || -1) if a
      @jis_x0208 = false if r && (a.nil? || r > a)
    end
    def __jis_reset
      return +"" unless @jis && @jis_x0208
      @jis_x0208 = false
      "\e(B".b
    end
    private :__tflags, :__jis_track, :__jis_reset

    def primitive_convert(src, dst, dst_offset = nil, dst_bytesize = nil, opts = nil)
      raise FrozenError, "can't modify frozen String: #{dst.inspect}" if dst.frozen?
      off = dst_offset.nil? ? dst.bytesize : dst_offset.to_int
      raise ArgumentError, "too big destination byte offset" if off > dst.bytesize
      max = dst_bytesize.nil? ? -1 : dst_bytesize.to_int
      partial = opts.is_a?(Hash) ? !!opts[:partial_input] : false
      # CRuby shortens the source buffer in place; its encoding never changes,
      # so restore it after each #replace (which adopts the argument's).
      src_enc = src.is_a?(String) ? src.encoding : nil
      input = @pending + (src.nil? ? "" : src.dup.force_encoding(@src_name))
      @pending = +""
      r = __transcode(input, @src_name, @dst_name, __tflags, __repl_bytes, max)
      if r.is_a?(String)
        out, code, consumed, cp, errb = r, nil, input.bytesize, nil, nil
      else
        out, code, consumed, cp, errb = r
      end
      __jis_track(out)
      out = out + __jis_reset if code.nil? && !partial
      dst.replace(dst.byteslice(0, off).to_s + out)
      dst.force_encoding(@dst_name)
      if src.is_a?(String) && !src.frozen? then src.replace(+""); src.force_encoding(src_enc) end
      rest = input.byteslice(consumed + (errb ? errb.bytesize : 0), input.bytesize).to_s
      case code
      when nil
        @errinfo = [:finished, nil, nil, nil, nil]; @last_error = nil
        :finished
      when 0
        again = __read_again(input, consumed, errb)
        stage_dst = __decode_stage_dst
        @errinfo = [:invalid_byte_sequence, @src_name.b, stage_dst.b, errb.b, again.b]
        @last_error = Encoding::InvalidByteSequenceError.new("#{errb.b.inspect} followed by #{again.b.inspect} on #{@src_name}")
                        .__set_info(@src_name, stage_dst, errb.b, again.b, false)
        @putback_buf = again.b
        if src.is_a?(String) && !src.frozen?
          src.replace(rest.byteslice(again.bytesize, rest.bytesize).to_s); src.force_encoding(src_enc)
        end
        # the read-again bytes stay inside the converter (#putback takes them out)
        @pending = again.dup.force_encoding(@src_name)
        :invalid_byte_sequence
      when 1
        @errinfo = [:undefined_conversion, "UTF-8".b, @dst_name.b, __err_char(errb, cp).b, +"".b]
        @last_error = Encoding::UndefinedConversionError.new(__undef_msg(format("U+%04X", cp), @dst_name))
                        .__set_info("UTF-8", @dst_name, __err_char(errb, cp))
        if src.is_a?(String) && !src.frozen? then src.replace(rest); src.force_encoding(src_enc) end
        :undefined_conversion
      when 4                                        # a source byte with no Unicode mapping (ASCII-8BIT)
        @errinfo = [:undefined_conversion, @src_name.b, "UTF-8".b, errb.b, +"".b]
        @last_error = Encoding::UndefinedConversionError.new(__undef_msg(errb.b.inspect, "UTF-8"))
                        .__set_info(@src_name, "UTF-8", errb.b)
        if src.is_a?(String) && !src.frozen? then src.replace(rest); src.force_encoding(src_enc) end
        :undefined_conversion
      when 2
        @pending = input.byteslice(consumed, input.bytesize).to_s
        @errinfo = [:destination_buffer_full, nil, nil, nil, nil]; @last_error = nil
        :destination_buffer_full
      else
        if partial
          @pending = input.byteslice(consumed, input.bytesize).to_s
          @errinfo = [:source_buffer_empty, nil, nil, nil, nil]; @last_error = nil
          :source_buffer_empty
        else
          @errinfo = [:incomplete_input, @src_name.b, __decode_stage_dst.b, errb.b, +"".b]
          @last_error = Encoding::InvalidByteSequenceError.new("incomplete #{errb.b.inspect} on #{@src_name}")
                          .__set_info(@src_name, __decode_stage_dst, errb.b, nil, true)
          :incomplete_input
        end
      end
    end

    # An invalid byte sequence is found while DECODING, i.e. on the src -> UTF-8
    # leg of the pivot; CRuby names that leg's destination.  With a UTF-8 source
    # there is no such leg and the real destination is reported.
    def __decode_stage_dst
      @src_name.upcase == "UTF-8" ? @dst_name : "UTF-8"
    end
    private :__decode_stage_dst

    # CRuby reports the byte it had to read (and put back) to decide the
    # sequence was invalid: only when the error bytes were a lead expecting more.
    def __read_again(input, consumed, errb)
      if errb.bytesize == 2 && @src_name.start_with?("UTF-16")   # a high surrogate reads the next unit to see it is no pair
        hi = @src_name.end_with?("LE") ? errb.getbyte(1) : errb.getbyte(0)
        return (hi & 0xFC) == 0xD8 ? input.byteslice(consumed + 2, 2).to_s.b : +""
      end
      nxt = input.byteslice(consumed + errb.bytesize, 1)
      return +"" if nxt.nil? || nxt.empty?
      b = errb.getbyte(0)
      return +"" if b.nil? || b < 0x80
      unless @src_name.upcase == "UTF-8"
        return errb.bytesize == 1 ? nxt.b : +""     # a lead byte of any multi-byte encoding
      end
      return +"" if b < 0xC0
      need = b < 0xE0 ? 2 : (b < 0xF0 ? 3 : 4)
      errb.bytesize < need ? nxt.b : +""
    end
    private :__read_again

    # CRuby names the LEG that failed.  A conversion that pivots through UTF-8
    # reads "<char> to <leg dst> in conversion from <src> to UTF-8 to <dst>";
    # a single-leg one (either side already UTF-8) just "<char> from <src> to <dst>".
    def __undef_msg(what, leg_dst)
      if leg_dst == "UTF-8" && @dst_name.upcase == "UTF-8" && @src_name.match?(/\A(?:Windows-(?!31J)|mac)/)
        "#{what} to UTF-8 in conversion from #{@src_name} to UTF-8"   # transcoder named WINDOWS-* / MAC* (see String#__undef_msg)
      elsif @src_name.upcase == "UTF-8" || @dst_name.upcase == "UTF-8"
        "#{what} from #{@src_name} to #{@dst_name}"
      else
        "#{what} to #{leg_dst} in conversion from #{@src_name} to UTF-8 to #{@dst_name}"
      end
    end
    private :__undef_msg

    # An undefined conversion is always detected on the Unicode side of the
    # pivot, so CRuby reports UTF-8 as the failing stage's source encoding and
    # the offending character in UTF-8 (ISO-8859-1 -> UTF-8 -> EUC-JP etc.).
    def __err_char(errb, cp)
      return cp.chr(Encoding::UTF_8) if cp
      (errb || +"").dup.force_encoding(Encoding::UTF_8)
    end
    private :__err_char

    def convert(str)
      raise ArgumentError, "converter already finished" if @finished
      input = @pending + str.dup.force_encoding(@src_name)
      @pending = +""
      r = __transcode(input, @src_name, @dst_name, __tflags, __repl_bytes, -1)
      if r.is_a?(String)
        @errinfo = [:source_buffer_empty, nil, nil, nil, nil]; @last_error = nil
        __jis_track(r)
        r = r.gsub("\n", "\r\n") if @crlf && @destination_encoding.ascii_compatible?
        return r.force_encoding(@dst_name)
      end
      out, code, consumed, cp, errb = r
      __jis_track(out)
      case code
      when 0
        again = __read_again(input, consumed, errb)
        stage_dst = __decode_stage_dst
        @errinfo = [:invalid_byte_sequence, @src_name.b, stage_dst.b, errb.b, again.b]
        e = Encoding::InvalidByteSequenceError.new("#{errb.b.inspect} followed by #{again.b.inspect} on #{@src_name}")
              .__set_info(@src_name, stage_dst, errb.b, again.b, false)
        @last_error = e
        raise e
      when 1
        @errinfo = [:undefined_conversion, "UTF-8".b, @dst_name.b, __err_char(errb, cp).b, +"".b]
        e = Encoding::UndefinedConversionError.new(__undef_msg(format("U+%04X", cp), @dst_name))
              .__set_info("UTF-8", @dst_name, __err_char(errb, cp))
        @last_error = e
        raise e
      when 4                                        # a source byte with no Unicode mapping (ASCII-8BIT)
        @errinfo = [:undefined_conversion, @src_name.b, "UTF-8".b, errb.b, +"".b]
        e = Encoding::UndefinedConversionError.new(__undef_msg(errb.b.inspect, "UTF-8"))
              .__set_info(@src_name, "UTF-8", errb.b)
        @last_error = e
        raise e
      else                                          # truncated tail: keep it for the next call
        @pending = input.byteslice(consumed, input.bytesize).to_s
        @errinfo = [:source_buffer_empty, nil, nil, nil, nil]; @last_error = nil
        out.force_encoding(@dst_name)
      end
    end

    def finish
      @finished = true
      r = @pending.empty? ? +"" : convert_finish_pending
      @pending = +""
      (r + __jis_reset).force_encoding(@dst_name)
    end
    def convert_finish_pending
      input = @pending
      r = __transcode(input, @src_name, @dst_name, __tflags, __repl_bytes, -1)
      return r if r.is_a?(String)
      out, code, consumed, _cp, errb = r
      __jis_track(out)
      if code == 3                                    # the input ended inside a character
        @pending = +""
        @errinfo = [:incomplete_input, @src_name.b, __decode_stage_dst.b, errb.b, +"".b]
        e = Encoding::InvalidByteSequenceError.new("incomplete #{errb.b.inspect} on #{@src_name}")
              .__set_info(@src_name, __decode_stage_dst, errb.b, nil, true)
        @last_error = e
        raise e
      elsif code == 0
        again = __read_again(input, consumed, errb)
        @pending = +""
        @errinfo = [:invalid_byte_sequence, @src_name.b, __decode_stage_dst.b, errb.b, again.b]
        e = Encoding::InvalidByteSequenceError.new("#{errb.b.inspect} followed by #{again.b.inspect} on #{@src_name}")
              .__set_info(@src_name, __decode_stage_dst, errb.b, again.b, false)
        @last_error = e
        raise e
      end
      out || +""
    end
    private :convert_finish_pending

    def insert_output(str)
      @pending_out = (@pending_out || +"") + str.to_s
      nil
    end
    # After an :invalid_byte_sequence the read-ahead bytes are dropped from the
    # source; #putback hands them back so conversion can resume from them.
    def putback(n = nil)
      buf = @putback_buf || +""
      cnt = n.nil? ? buf.bytesize : n.to_int
      cnt = buf.bytesize if cnt > buf.bytesize
      r = buf.byteslice(0, cnt).to_s
      @putback_buf = buf.byteslice(cnt, buf.bytesize).to_s
      @pending = @pending.byteslice(cnt, @pending.bytesize).to_s if cnt > 0 && @pending.b.start_with?(r)
      r.force_encoding(@src_name)
    end
  end
  class CompatibilityError < EncodingError; end
  class ConverterNotFoundError < EncodingError; end

  # The conversion-failure pair carries the transcoding stage that failed:
  # which encodings were in play and the offending character / bytes.
  class UndefinedConversionError < EncodingError
    attr_reader :source_encoding_name, :destination_encoding_name, :error_char
    def source_encoding = Encoding.find(@source_encoding_name)
    def destination_encoding = Encoding.find(@destination_encoding_name)
    def __set_info(src, dst, char)   # :nodoc:
      @source_encoding_name = src
      @destination_encoding_name = dst
      @error_char = char
      self
    end
  end

  class InvalidByteSequenceError < EncodingError
    attr_reader :source_encoding_name, :destination_encoding_name, :error_bytes, :readagain_bytes
    def source_encoding = Encoding.find(@source_encoding_name)
    def destination_encoding = Encoding.find(@destination_encoding_name)
    def incomplete_input? = @incomplete_input.nil? ? nil : !!@incomplete_input
    def __set_info(src, dst, errb, again, incomplete)   # :nodoc:
      @source_encoding_name = src
      @destination_encoding_name = dst
      @error_bytes = errb
      @readagain_bytes = (again.nil? || again.empty?) ? nil : again
      @incomplete_input = incomplete
      self
    end
  end
end
class String
  # Unicode normalization lives in lib/unicode_normalize (CRuby's own pure-Ruby
  # implementation, vendored); it is loaded on first use like CRuby does — once:
  # a require per call walked $LOAD_PATH x $LOADED_FEATURES every time (addressable's
  # URI.parse normalizes each component: 11% of ruby-bench's addressable-equality)
  def unicode_normalize(form = :nfc)
    require "unicode_normalize/normalize" unless defined?(UnicodeNormalize.normalize)
    UnicodeNormalize.normalize(self, form)
  end
  def unicode_normalize!(form = :nfc) = replace(unicode_normalize(form))
  def unicode_normalized?(form = :nfc)
    require "unicode_normalize/normalize" unless defined?(UnicodeNormalize.normalized?)
    UnicodeNormalize.normalized?(self, form)
  end

  # scrub! — scrub を self に反映。変化がなくても self を返す (CRuby)。
  def scrub!(repl = nil, &block)
    r = repl.nil? ? scrub(&block) : scrub(repl, &block)
    replace(r) unless r == self   # a valid (even frozen) string is left untouched
    self
  end

  # encoding is tracked as a small tag in the string header (0 UTF-8, 1 US-ASCII,
  # 2 ASCII-8BIT); the C primitives read/set it.  Only these three encodings are
  # distinguished — enough for #encoding / #force_encoding / #b and the ASCII /
  # binary specs.  (Full per-encoding semantics / negotiation are out of scope.)
  ENC_BY_TAG__ = [Encoding::UTF_8, Encoding::US_ASCII, Encoding::ASCII_8BIT].freeze   # tags 0..2
  def encoding
    e = ENC_BY_TAG__[__encoding_tag]
    return e if e
    # "other" (index 3+): by stored name.  A special name ("internal" etc.)
    # that was unset when force_encoding ran resolves to BINARY, as CRuby's
    # rb_to_encoding does.
    Encoding.find(__encoding_name) || Encoding::ASCII_8BIT
  end
  # force_encoding / b are C methods (builtins/string.c).

  # encode([to][, from][, opts]) — real byte-level transcoding via __transcode
  # (builtins/transcode.c).  Encodings koruby has no converter for still convert
  # when the content is 7-bit, exactly as CRuby does.
  # CRuby names the LEG of the conversion that failed: one that pivots through
  # UTF-8 reads "<char> to <leg dst> in conversion from <src> to UTF-8 to <dst>",
  # a single-leg one (either side already UTF-8) just "<char> from <src> to <dst>".
  def __undef_msg(what, leg_dst, src, dst)
    # CRuby registers the Windows-* / mac* transcoders as WINDOWS-* / MAC*, so the
    # failing leg never matches the converter's names and gets the long form
    if leg_dst == "UTF-8" && dst.upcase == "UTF-8" && src.match?(/\A(?:Windows-(?!31J)|mac)/)
      "#{what} to UTF-8 in conversion from #{src} to UTF-8"
    elsif src.upcase == "UTF-8" || dst.upcase == "UTF-8"
      "#{what} from #{src} to #{dst}"
    else
      "#{what} to #{leg_dst} in conversion from #{src} to UTF-8 to #{dst}"
    end
  end
  private :__undef_msg

  def __enc_arg(v)                            # Encoding / String / #to_str → name
    return nil if v.nil?
    return v.name if v.is_a?(Encoding)
    return v if v.is_a?(String)
    raise TypeError, "no implicit conversion of #{v.class} into String" unless v.respond_to?(:to_str)
    n = v.to_str
    raise TypeError, "no implicit conversion of #{v.class} into String" unless n.is_a?(String)
    n
  end
  private :__enc_arg

  # UTF-16 / UTF-32 は BOM で endian を決める dummy encoding。具体的な
  # (BE/LE) 版に読み替えて変換し、出力側には BOM を付ける。
  BOM_DUMMY__ = { "UTF-16" => "UTF-16BE", "UTF-32" => "UTF-32BE" }.freeze
  BOM_BYTES__ = { "UTF-16BE" => "\xFE\xFF".b, "UTF-16LE" => "\xFF\xFE".b,
                  "UTF-32BE" => "\x00\x00\xFE\xFF".b, "UTF-32LE" => "\xFF\xFE\x00\x00".b }.freeze
  private def __bom_dummy(name) = name && BOM_DUMMY__[name.upcase]
  # BOM を剥がし、[具体エンコーディング名, 本体] を返す。BOM が無いのは
  # CRuby では不正バイト列。
  private def __bom_strip(bin, default)
    ["#{default[0, 6]}BE", "#{default[0, 6]}LE"].each do |k|
      b = BOM_BYTES__[k]
      return [k, bin.byteslice(b.bytesize, bin.bytesize - b.bytesize)] if bin.start_with?(b)
    end
    raise Encoding::InvalidByteSequenceError.new("#{bin[0, 2].inspect} on #{encoding.name}")
  end

  # encode / encode! with these arguments (no options) would convert nothing
  def __encode_noop?(args)
    if args.empty?
      di = Encoding.default_internal
      di.nil? || __enc_same?(di)
    else
      args.size == 1 && __enc_same?(args[0])
    end
  end
  private :__encode_noop?

  def encode(*args)
    # nothing to convert (CRuby copies): the string's own encoding, or no target while default_internal is
    # unset or is that encoding (Rails sets it to UTF-8; ActionView's OutputBuffer does `encode!` with no
    # argument) — no Encoding.find either side
    return dup if __encode_noop?(args)
    opts = args.last.is_a?(Hash) ? args.pop : {}
    to_name   = __enc_arg(args[0])
    from_name = __enc_arg(args[1]) || encoding.name
    bt = __bom_dummy(to_name)
    bf = __bom_dummy(from_name)
    if bt || bf
      src = self
      if bf
        from_name, body = __bom_strip(dup.force_encoding("ASCII-8BIT"), bf)
        src = body.force_encoding(from_name)
      end
      return src.encode(to_name, from_name, opts) unless bt
      out = src.encode(bt, from_name, opts)
      return (BOM_BYTES__[bt] + out.b).force_encoding(to_name)
    end
    if to_name.nil?
      di = Encoding.default_internal
      if di.nil?   # no conversion; invalid: :replace still scrubs (CRuby)
        s = __encode_decorate(dup, opts).force_encoding(from_name)
        return opts[:invalid] == :replace ? s.scrub(*[opts[:replace]].compact) : s
      end
      to_name = di.name
    end
    tenc = Encoding.__find_or_nil(to_name)
    senc = Encoding.__find_or_nil(from_name)
    same = to_name.casecmp(from_name) == 0 || (!tenc.nil? && tenc == senc)   # "sjis" is Windows-31J
    if (tenc.nil? || senc.nil?) && !same
      raise Encoding::ConverterNotFoundError, "code converter not found (#{from_name} to #{to_name})"
    end
    src = __encode_decorate(same ? dup : dup.force_encoding(from_name), opts)

    xml = opts[:xml]
    if xml
      raise ArgumentError, "unexpected value for xml option: #{xml}" unless xml == :text || xml == :attr
      src = src.gsub("&", "&amp;").gsub("<", "&lt;").gsub(">", "&gt;")
      src = %Q{"#{src.gsub('"', "&quot;")}"} if xml == :attr
    end

    # Same encoding on both sides: CRuby does no conversion at all — invalid
    # bytes survive — UNLESS invalid:/xml: asks for them to be rewritten.
    if same && !(opts[:invalid] == :replace || xml)
      return (tenc ? src.force_encoding(to_name) : src)
    end

    flags = 0
    flags |= 1 if opts[:invalid] == :replace
    flags |= 2 if opts[:undef] == :replace
    flags |= 4 if xml
    if same && !xml && opts[:invalid] == :replace   # nothing to convert: scrub (a round trip would rewrite CP932's ED/EE rows)
      src = src.force_encoding(senc) if senc
      return src.scrub(*[opts[:replace]].compact).force_encoding(to_name)
    end
    unless __transcodable?(to_name) && __transcodable?(from_name)
      # 7-bit content needs no converter at all (CRuby allows it)
      return src.force_encoding(to_name) if src.ascii_only? && tenc.ascii_compatible?
      raise Encoding::ConverterNotFoundError, "code converter not found (#{senc.name} to #{tenc.name})"
    end

    # The replacement is inserted verbatim, so it has to be in the TARGET
    # encoding already.  CRuby's default is U+FFFD where representable, "?" not.
    repl = opts[:replace]
    repl = repl.to_str if !repl.nil? && !repl.is_a?(String)
    if repl.nil?
      repl = __transcode("\uFFFD", "UTF-8", to_name, 0, "")
      repl = __transcode("?", "UTF-8", to_name, 0, "") unless repl.is_a?(String)
    elsif repl.encoding.name.casecmp(to_name) != 0
      conv = __transcode(repl, repl.encoding.name, to_name, 0, "")
      raise Encoding::UndefinedConversionError, "replacement not representable" unless conv.is_a?(String)
      repl = conv
    end

    fb = opts[:fallback]
    out = +""
    pos_src = src
    loop do
      r = __transcode(pos_src, from_name, to_name, flags, repl)
      if r.is_a?(String)
        out = out.empty? ? r : (out + r)
        break
      end
      partial, code, idx, cp, ch = r
      out += partial
      if code == 0 || code == 3
        raise Encoding::InvalidByteSequenceError.new("#{ch.b.inspect} on #{senc.name}")
                .__set_info(senc.name, tenc.name, ch.b, nil, code == 3)
      end
      rep = __encode_fallback(fb, ch)
      if rep.nil?
        # code 4: a SOURCE byte with no Unicode mapping (ASCII-8BIT's high half),
        # so the failing leg is src -> UTF-8 and the char is the raw byte.
        raise Encoding::UndefinedConversionError
                .new(code == 4 ? __undef_msg(ch.b.inspect, "UTF-8", senc.name, tenc.name)
                               : __undef_msg(format("U+%04X", cp), tenc.name, senc.name, tenc.name))
                .__set_info(*(code == 4 ? [senc.name, "UTF-8", ch.b]
                                        : ["UTF-8", tenc.name, cp ? cp.chr(Encoding::UTF_8) : ch.dup.force_encoding(Encoding::UTF_8)]))
      end
      conv = __transcode(rep, rep.encoding.name, to_name, 0, repl)
      raise ArgumentError, "too big fallback string" unless conv.is_a?(String)
      out += conv
      pos_src = pos_src.byteslice(idx + ch.bytesize, pos_src.bytesize).force_encoding(from_name)
    end
    out.force_encoding(to_name)
  end

  # newline decorators, applied before the conversion (all ASCII edits)
  def __encode_decorate(r, opts)
    if opts[:universal_newline] then r.gsub(/\r\n|\r/, "\n")
    elsif opts[:cr_newline]     then r.gsub("\n", "\r")
    elsif opts[:crlf_newline]   then r.gsub("\n", "\r\n")
    else r
    end
  end
  private :__encode_decorate

  # `fallback:` lookup: Hash-like via #[], callable via #call, anything else is
  # "no replacement" (nil) and the caller raises UndefinedConversionError.
  def __encode_fallback(fb, ch)
    return nil if fb.nil?
    v = if fb.is_a?(Hash) || (!fb.respond_to?(:call) && fb.respond_to?(:[]))
          fb[ch]
        elsif fb.respond_to?(:call)
          fb.call(ch)
        else
          nil
        end
    return nil if v.nil?
    return v if v.is_a?(String)
    raise TypeError, "no implicit conversion of #{v.class} into String" unless v.respond_to?(:to_str)
    s = v.to_str
    raise TypeError, "no implicit conversion of #{v.class} into String" unless s.is_a?(String)
    s
  end
  private :__encode_fallback

  # #replace copies the source's bytes; take the target encoding from the
  # already-converted result rather than re-parsing the arguments.
  def encode!(*args, **opts)
    # nothing to convert: only the modifiable check (frozen raises, chilled warns) as CRuby's str_modifiable
    return __set_encoding_tag(__encoding_tag) if opts.empty? && __encode_noop?(args)
    e = opts.empty? ? encode(*args) : encode(*args, **opts)
    enc = e.encoding
    replace(e)
    force_encoding(enc)
  end
end
class Symbol
  # A Symbol carries the encoding of the String it was interned from; #to_s
  # hands that tag back, so ask the String.
  def encoding
    to_s.encoding
  end
end
class Regexp
  # Encoding of the pattern.  koruby distinguishes only the ASCII-compatible
  # encodings (US-ASCII / UTF-8 / ASCII-8BIT); the /e (EUC-JP) and /s (Windows-31J)
  # source options need real transcoding and are out of scope.  A 7-bit-ASCII
  # pattern is US-ASCII; otherwise it carries its source String's encoding.
  def encoding
    # __source_raw, not #source: #source reports THIS method's answer as its tag.
    src = __source_raw
    return Encoding::BINARY if src.nil?            # Regexp.allocate: no pattern yet (CRuby)
    # An ASCII-incompatible source (UTF-16 etc.) reports itself directly: the
    # \u scan below would have to match against it, and matching such a String
    # is exactly what raises Encoding::CompatibilityError.
    return src.encoding unless src.encoding.ascii_compatible?
    utf8 = __utf8_escape?(src)
    o = options
    if (o & 32) != 0                               # /n (NOENCODING)
      # a \xNN escape above 0x7f makes the pattern binary; otherwise it is
      # plain 7-bit and CRuby reports US-ASCII
      bin = src.scan(/\\x([0-9a-fA-F]{1,2})/).any? { |h| h[0].to_i(16) > 0x7f }
      return (bin || !src.ascii_only?) ? Encoding::ASCII_8BIT : Encoding::US_ASCII
    end
    # /e and /s fix the pattern to EUC-JP / Windows-31J; koruby does not
    # transcode, so only the reported encoding follows the modifier.
    h = __enc_hint
    return Encoding.find(h) if h
    return src.encoding unless src.encoding.ascii_compatible?   # UTF-16/32 … pin themselves
    return Encoding::UTF_8 if utf8
    return src.encoding if fixed_encoding?        # pinned: the source's own encoding
    src.ascii_only? ? Encoding::US_ASCII : src.encoding
  end

  # A \u / \u{…} escape whose codepoint is outside 7-bit ASCII forces UTF-8, even
  # when the escape text itself is ASCII (CRuby).  Escapes that stay 7-bit do not.
  private def __utf8_escape?(src)
    src.gsub("\\\\", "").scan(/\\u(?:\{([0-9a-fA-F][0-9a-fA-F ]*)\}|([0-9a-fA-F]{4}))/).any? do |brace, plain|   # `\\u` is not an escape
      (brace ? brace.split : [plain]).any? { |h| h.to_i(16) > 0x7f }
    end
  end

  # CRuby's rb_reg_source hands back the compiled pattern, which carries the
  # Regexp's own encoding; koruby's literal parser always builds UTF-8 bytes.
  def source
    s = __source_raw
    raise TypeError, "uninitialized Regexp" if s.nil?
    e = encoding
    s.encoding == e ? s : s.dup.force_encoding(e)
  end
end

# Grapheme clusters of a UTF-16 / UTF-32 string: segmented as its UTF-8 form, each cluster handed back in the
# string's own encoding (the C segmenter reads UTF-8).
class String
  alias_method :__grapheme_clusters_raw, :grapheme_clusters
  alias_method :__each_grapheme_cluster_raw, :each_grapheme_cluster
  private :__grapheme_clusters_raw, :__each_grapheme_cluster_raw
  WIDE_UNICODE__ = [Encoding::UTF_16LE, Encoding::UTF_16BE, Encoding::UTF_32LE, Encoding::UTF_32BE].freeze
  private_constant :WIDE_UNICODE__

  def grapheme_clusters(&blk)
    return __grapheme_clusters_raw(&blk) unless WIDE_UNICODE__.include?(encoding) && valid_encoding?
    e = encoding
    r = encode(Encoding::UTF_8).__send__(:__grapheme_clusters_raw).map { |g| g.encode(e) }
    return r unless blk
    r.each(&blk)
    self
  end

  def each_grapheme_cluster(&blk)
    return __each_grapheme_cluster_raw(&blk) unless WIDE_UNICODE__.include?(encoding) && valid_encoding?
    return to_enum(:each_grapheme_cluster) { grapheme_clusters.size } unless blk
    grapheme_clusters.each(&blk)
    self
  end

  # tr / delete / count / squeeze / tr_s (and the bang forms) of a UTF-16 / UTF-32 string, handed here by the
  # C methods (which scan ASCII-compatible bytes): run on the UTF-8 form, result back in the string's encoding.
  def __korb_wide_tr(m, *args)
    e = encoding
    args = args.map do |a|
      raise Encoding::CompatibilityError, "incompatible character encodings: #{e} and #{a.encoding}" unless Encoding.compatible?(self, a)
      a.encode(Encoding::UTF_8)
    end
    raise ArgumentError, "invalid byte sequence in #{e}" unless valid_encoding?
    u = encode(Encoding::UTF_8)
    r = u.__send__(m, *args)
    if m.end_with?("!")
      return nil if r.nil?
      replace(u.encode(e))
      return self
    end
    r.is_a?(String) ? r.encode(e) : r
  end
  private :__korb_wide_tr
end

class String
  # String#rindex / #byterindex with a \G pattern: \G is the limit `stopb` (a byte offset) at every start, so
  # the part before it must end there and the part after start there.  Returns [position, MatchData] for the
  # latest start (the position in characters unless `bytes`), or nil.  The MatchData is the two halves matched
  # in a row from that start (its groups may split differently from the engine's own backward search).
  private def __rindex_g(re, stopb, bytes)
    src = re.source
    i = src.index("\\G")
    return nil unless i
    before, after = src[0, i], src[i + 2..]
    rest = Regexp.escape(byteslice(stopb..) || "")
    head = Regexp.new("\\G(?:#{before})(?=#{rest}\\z)", re.options)
    tail = Regexp.new("\\G(?:#{after})", re.options)
    whole = Regexp.new("\\G(?:#{before})(?:#{after})", re.options)
    stop_c = byteslice(0, stopb).length
    return nil unless tail.match?(self, stop_c)
    stop_c.downto(0) do |ci|
      next unless head.match?(self, ci)
      m = whole.match(self, ci) or next
      return [bytes ? m.byteoffset(0)[0] : m.begin(0), m]
    end
    nil
  end
end
