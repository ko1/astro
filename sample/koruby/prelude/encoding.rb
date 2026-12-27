# Minimal Encoding: enough for constant references and identity comparison so
# specs that mention Encoding::X in setup don't crash.  Per-string encoding
# tracking is out of scope (String#encoding returns UTF-8, the default).
class Encoding
  def initialize(name); @name = name.dup.force_encoding("US-ASCII").freeze; ascii_compatible?; freeze; end   # frozen US-ASCII, as CRuby's; the Encoding itself is frozen (its @__ac is computed first)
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
  NON_AC_NAMES__ = { "UTF-7" => true, "IBM037" => true }.freeze   # IBM037: EBCDIC
  private_constant :NON_AC_NAMES__
  def ascii_compatible?
    ac = @__ac   # computed once per Encoding: ActionView asks on every buffer append (13 a request)
    return ac unless ac.nil?
    n = @name.upcase
    # no String#==: the performance warning for `class String; undef ==` asks this while it is gone
    @__ac = !(n.start_with?("UTF-16") || n.start_with?("UTF-32") || NON_AC_NAMES__.key?(n) ||
              n.start_with?("ISO-2022") || n.start_with?("CP502"))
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
  class << self   # CRuby has no Encoding.new: the prelude above made every instance it needs
    alias_method :__new, :new
    undef_method :new
  end
  Stateless_ISO_2022_JP_KDDI = STATELESS_ISO_2022_JP_KDDI unless const_defined?(:Stateless_ISO_2022_JP_KDDI, false)
  @@__default_external = @@__locale = UTF_8
  @@__default_internal = nil
  def self.default_external; @@__default_external; end
  # Both setters take an Encoding, a String, or anything with #to_str; anything
  # else is a TypeError, and default_external may not be nil (CRuby).
  def self.__to_enc(v, what)
    return v if v.is_a?(Encoding)
    return find(v) if v.is_a?(String)
    unless v.respond_to?(:to_str, true)
      raise TypeError, "no implicit conversion of #{Kernel.__cname(v)} into String"
    end
    n = v.to_str
    raise TypeError, "can't convert #{Kernel.__cname(v)} into String (#{Kernel.__cname(v)}#to_str gives #{Kernel.__cname(n)})" unless n.is_a?(String)
    find(n)
  end
  def self.default_external=(e)
    raise ArgumentError, "default external can not be nil" if e.nil?
    # the C side mirrors it: #inspect escapes a string whose encoding is not this
    __enc_sync__(@@__locale, @@__default_internal, @@__default_external = __to_enc(e, :external))
  end
  def self.default_internal; @@__default_internal; end
  def self.default_internal=(e); __enc_sync__(@@__locale, @@__default_internal = (e.nil? ? nil : __to_enc(e, :internal)), @@__default_external); end
  # Encoding.find(name) → the Encoding constant whose #name matches (case-folded),
  # else a fresh Encoding of that name (used by String#encoding for "other").
  @@__find_exact = {}   # name String as given (frozen) → Encoding, filled by find's memo hits
  # force_encoding(obj) found no encoding for obj.to_str: the message names obj (what #to_s says), not the String (CRuby)
  def self.__find_shown(name, shown)
    find(name)
  rescue ArgumentError => e
    raise unless e.message.start_with?("unknown encoding name - ")
    raise ArgumentError, "unknown encoding name - #{shown}"
  end
  private_class_method :__find_shown

  def self.find(name)
    if String === name && (hit = @@__find_exact[name])   # a name found before, as written (not the special ones)
      return hit
    end
    # CRuby takes an Encoding, a String, or anything with #to_str — a Symbol is
    # a TypeError, not a name.
    n = if Encoding === name then name.name
        elsif String === name then name
        elsif Kernel.__resp(name, :to_str, true)   # StringValue: rb_check_funcall, private ok
          r = name.__send__(:to_str)
          raise TypeError, "can't convert #{Kernel.__cname(name)} into String (#{Kernel.__cname(name)}#to_str gives #{Kernel.__cname(r)})" unless r.is_a?(String)
          r
        else raise TypeError, "no implicit conversion of #{Kernel.__cname(name)} into String"
        end
    raise ArgumentError, "invalid encoding name (non ASCII)" unless n.encoding.ascii_compatible?
    return default_external if n == 'external' || n == 'filesystem'
    return @@__locale if n == 'locale'   # fixed at startup; default_external= must not move it
    return default_internal if n == 'internal'
    key = n.upcase
    hit = (@@__find_memo ||= __enc_name_table)[key]   # scanning every alias and constant per call was hot (rspec); seeded by name from C
    return @@__find_exact[n.frozen? ? n : n.dup.freeze] = hit if hit
    # Resolve an alias first, so find("BINARY") is Encoding::ASCII_8BIT itself
    # rather than a fresh Encoding that merely prints the same.
    aliases.each { |a, canon| (n = canon; break) if a.upcase == key }
    constants.each do |cn|
      e = const_get(cn)
      return @@__find_memo[key] = e if e.is_a?(Encoding) && (e.name == n || e.name.upcase == n.upcase)
    end
    raise ArgumentError, "invalid encoding name (NUL byte)" if n.encoding.ascii_compatible? && n.include?("\0")   # only a miss can have one (StringValueCStr in rb_enc_find_index)
    raise ArgumentError, "unknown encoding name - #{String === name ? n : name}"   # str_to_encindex names the argument itself (its #to_s)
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
      'filesystem' => default_external.name, 'internal' => default_internal&.name }.compact
  end
  def self.list
    r = []; constants.each { |cn| e = const_get(cn); r << e if e.is_a?(Encoding) && !r.include?(e) }; r
  end
  def self.name_list; list.map(&:name) + aliases.keys; end
  # The charmap of the process locale (nl_langinfo(CODESET)), fixed at startup
  # like setlocale(): "C"/"POSIX" is ANSI_X3.4-1968 on glibc, "xx_XX.UTF-8" is
  # UTF-8, anything else falls back to the default external encoding's name.
  LOCALE_CHARMAP__ = __locale_charmap__   # nl_langinfo(CODESET), decided at run time in C (an unusable locale is "C")
  private_constant :LOCALE_CHARMAP__
  # CRuby fixes Encoding.find('locale') at startup: default_external= must not
  # move it, and every string that crosses the OS boundary carries it.
  __enc_sync__(@@__locale = (LOCALE_CHARMAP__ == "UTF-8" ? UTF_8 : LOCALE_CHARMAP__ == "ANSI_X3.4-1968" ? US_ASCII : (find(LOCALE_CHARMAP__) rescue US_ASCII)), @@__default_internal, @@__default_external = @@__locale)   # default_external starts as the locale (-E overrides it afterwards)
  def self.locale_charmap; LOCALE_CHARMAP__.dup; end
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
  def self.__enc_of(x)   # rb_enc_get_index: only encoding-capable objects; a user object's #encoding is not asked
    case x
    when Encoding then x
    when String, Symbol, Regexp then x.encoding
    when IO then x.internal_encoding || x.external_encoding
    end
  end
  private_class_method :__enc_of
  def self.compatible?(a, b)
    ea = __enc_of(a)
    eb = __enc_of(b)
    return nil if ea.nil? || eb.nil?
    return ea if ea == eb
    sa = a.is_a?(String) ? a : nil   # enc_compatible_latter: a Symbol is not a T_STRING
    sb = b.is_a?(String) ? b : nil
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
  # A port of CRuby's rb_econv (transcode.c): a chain of transcoders, each with its own output buffer, that
  # reads one byte at a time and can stop and resume anywhere (destination full, source empty, after
  # output, errors).  Each transcoder's character step is __tc_char (C) or a stateful one written here.
  class Converter
    INVALID_MASK                = 0x0f
    INVALID_REPLACE             = 0x02
    UNDEF_MASK                  = 0xf0
    UNDEF_REPLACE               = 0x20
    UNDEF_HEX_CHARREF           = 0x30
    PARTIAL_INPUT               = 0x20000
    AFTER_OUTPUT                = 0x40000
    UNIVERSAL_NEWLINE_DECORATOR = 0x100
    LF_NEWLINE_DECORATOR        = 0x4000
    CRLF_NEWLINE_DECORATOR      = 0x1000
    CR_NEWLINE_DECORATOR        = 0x2000
    XML_TEXT_DECORATOR          = 0x8000
    XML_ATTR_CONTENT_DECORATOR  = 0x10000
    XML_ATTR_QUOTE_DECORATOR    = 0x100000
    NEWLINE_MASK__ = 0x7f00
    ERROR_HANDLER_MASK__ = 0xff

    # CRuby's transcoders in registration order (transdb.h): "src>dst <input unit><d|e|c>" (decoder,
    # encoder, converter by asciicompat type); a decorator has an empty src.
    TABLE__ = <<~'T'
Big5>UTF-8 1c
UTF-8>Big5 1c
CP950>UTF-8 1c
UTF-8>CP950 1c
Big5-HKSCS>UTF-8 1c
UTF-8>Big5-HKSCS 1c
CP951>UTF-8 1c
UTF-8>CP951 1c
Big5-UAO>UTF-8 1c
UTF-8>Big5-UAO 1c
CESU-8>UTF-8 1d
UTF-8>CESU-8 1e
GB2312>UTF-8 1c
GB12345>UTF-8 1c
UTF-8>GB2312 1c
UTF-8>GB12345 1c
IBM037>ISO-8859-1 1d
ISO-8859-1>IBM037 1e
UTF8-DoCoMo>UTF8-KDDI 1c
UTF8-DoCoMo>UTF8-SoftBank 1c
UTF8-DoCoMo>UTF-8 1c
UTF8-KDDI>UTF8-DoCoMo 1c
UTF8-KDDI>UTF8-SoftBank 1c
UTF8-KDDI>UTF-8 1c
UTF8-SoftBank>UTF8-DoCoMo 1c
UTF8-SoftBank>UTF8-KDDI 1c
UTF8-SoftBank>UTF-8 1c
UTF-8>UTF8-DoCoMo 1c
UTF-8>UTF8-KDDI 1c
UTF-8>UTF8-SoftBank 1c
stateless-ISO-2022-JP-KDDI>UTF8-KDDI 1c
UTF8-KDDI>stateless-ISO-2022-JP-KDDI 1c
ISO-2022-JP-KDDI>stateless-ISO-2022-JP-KDDI 1d
stateless-ISO-2022-JP-KDDI>ISO-2022-JP-KDDI 1e
SJIS-DOCOMO>UTF8-DOCOMO 1c
UTF8-DOCOMO>SJIS-DOCOMO 1c
SJIS-KDDI>UTF8-KDDI 1c
UTF8-KDDI>SJIS-KDDI 1c
SJIS-SoftBank>UTF8-SoftBank 1c
UTF8-SoftBank>SJIS-SoftBank 1c
>amp_escape 1c
>xml_text_escape 1c
>xml_attr_content_escape 1c
>xml_attr_quote 1e
GB18030>UTF-8 1c
UTF-8>GB18030 1c
GBK>UTF-8 1c
UTF-8>GBK 1c
ISO-2022-JP>stateless-ISO-2022-JP 1d
stateless-ISO-2022-JP>ISO-2022-JP 1e
stateless-ISO-2022-JP>EUC-JP 1c
EUC-JP>stateless-ISO-2022-JP 1c
CP50220>cp51932 1d
CP50221>cp51932 1d
CP51932>CP50221 1e
CP51932>CP50220 1e
EUC-JP>Shift_JIS 1c
Shift_JIS>EUC-JP 1c
EUC-JP>UTF-8 1c
eucJP-ms>UTF-8 1c
CP51932>UTF-8 1c
EUC-JIS-2004>UTF-8 1c
UTF-8>EUC-JP 1c
UTF-8>eucJP-ms 1c
UTF-8>CP51932 1c
UTF-8>EUC-JIS-2004 1c
Shift_JIS>UTF-8 1c
Windows-31J>UTF-8 1c
UTF-8>Shift_JIS 1c
UTF-8>Windows-31J 1c
UTF-8>EUC-KR 1c
EUC-KR>UTF-8 1c
UTF-8>CP949 1c
CP949>UTF-8 1c
>universal_newline 1c
>crlf_newline 1c
>cr_newline 1c
>lf_newline 1c
US-ASCII>UTF-8 1c
UTF-8>US-ASCII 1c
ASCII-8BIT>UTF-8 1c
UTF-8>ASCII-8BIT 1c
ISO-8859-1>UTF-8 1c
UTF-8>ISO-8859-1 1c
ISO-8859-2>UTF-8 1c
UTF-8>ISO-8859-2 1c
ISO-8859-3>UTF-8 1c
UTF-8>ISO-8859-3 1c
ISO-8859-4>UTF-8 1c
UTF-8>ISO-8859-4 1c
ISO-8859-5>UTF-8 1c
UTF-8>ISO-8859-5 1c
ISO-8859-6>UTF-8 1c
UTF-8>ISO-8859-6 1c
ISO-8859-7>UTF-8 1c
UTF-8>ISO-8859-7 1c
ISO-8859-8>UTF-8 1c
UTF-8>ISO-8859-8 1c
ISO-8859-9>UTF-8 1c
UTF-8>ISO-8859-9 1c
ISO-8859-10>UTF-8 1c
UTF-8>ISO-8859-10 1c
ISO-8859-11>UTF-8 1c
UTF-8>ISO-8859-11 1c
ISO-8859-13>UTF-8 1c
UTF-8>ISO-8859-13 1c
ISO-8859-14>UTF-8 1c
UTF-8>ISO-8859-14 1c
ISO-8859-15>UTF-8 1c
UTF-8>ISO-8859-15 1c
ISO-8859-16>UTF-8 1c
UTF-8>ISO-8859-16 1c
WINDOWS-874>UTF-8 1c
UTF-8>WINDOWS-874 1c
WINDOWS-1250>UTF-8 1c
UTF-8>WINDOWS-1250 1c
WINDOWS-1251>UTF-8 1c
UTF-8>WINDOWS-1251 1c
WINDOWS-1252>UTF-8 1c
UTF-8>WINDOWS-1252 1c
WINDOWS-1253>UTF-8 1c
UTF-8>WINDOWS-1253 1c
WINDOWS-1254>UTF-8 1c
UTF-8>WINDOWS-1254 1c
WINDOWS-1255>UTF-8 1c
UTF-8>WINDOWS-1255 1c
WINDOWS-1256>UTF-8 1c
UTF-8>WINDOWS-1256 1c
WINDOWS-1257>UTF-8 1c
UTF-8>WINDOWS-1257 1c
IBM437>UTF-8 1c
UTF-8>IBM437 1c
IBM720>UTF-8 1c
UTF-8>IBM720 1c
IBM737>UTF-8 1c
UTF-8>IBM737 1c
IBM775>UTF-8 1c
UTF-8>IBM775 1c
IBM852>UTF-8 1c
UTF-8>IBM852 1c
IBM855>UTF-8 1c
UTF-8>IBM855 1c
IBM857>UTF-8 1c
UTF-8>IBM857 1c
IBM860>UTF-8 1c
UTF-8>IBM860 1c
IBM861>UTF-8 1c
UTF-8>IBM861 1c
IBM862>UTF-8 1c
UTF-8>IBM862 1c
IBM863>UTF-8 1c
UTF-8>IBM863 1c
IBM864>UTF-8 1c
UTF-8>IBM864 1c
IBM865>UTF-8 1c
UTF-8>IBM865 1c
IBM866>UTF-8 1c
UTF-8>IBM866 1c
IBM869>UTF-8 1c
UTF-8>IBM869 1c
MACCROATIAN>UTF-8 1c
UTF-8>MACCROATIAN 1c
MACCYRILLIC>UTF-8 1c
UTF-8>MACCYRILLIC 1c
MACGREEK>UTF-8 1c
UTF-8>MACGREEK 1c
MACICELAND>UTF-8 1c
UTF-8>MACICELAND 1c
MACROMAN>UTF-8 1c
UTF-8>MACROMAN 1c
MACROMANIA>UTF-8 1c
UTF-8>MACROMANIA 1c
MACTURKISH>UTF-8 1c
UTF-8>MACTURKISH 1c
MACUKRAINE>UTF-8 1c
UTF-8>MACUKRAINE 1c
KOI8-U>UTF-8 1c
UTF-8>KOI8-U 1c
KOI8-R>UTF-8 1c
UTF-8>KOI8-R 1c
TIS-620>UTF-8 1c
UTF-8>TIS-620 1c
CP850>UTF-8 1c
UTF-8>CP850 1c
CP852>UTF-8 1c
UTF-8>CP852 1c
CP855>UTF-8 1c
UTF-8>CP855 1c
UTF-8>UTF8-MAC 1c
UTF8-MAC>UTF-8 1e
UTF-16BE>UTF-8 2d
UTF-8>UTF-16BE 1e
UTF-16LE>UTF-8 2d
UTF-8>UTF-16LE 1e
UTF-32BE>UTF-8 4d
UTF-8>UTF-32BE 1e
UTF-32LE>UTF-8 4d
UTF-8>UTF-32LE 1e
UTF-16>UTF-8 2d
UTF-32>UTF-8 4d
UTF-8>UTF-16 1e
UTF-8>UTF-32 1e
    T

    def self.__tab
      @tab ||= begin
        h = {}
        TABLE__.each_line do |l|
          sd, ut = l.split(" ")
          s, d = sd.split(">", 2)
          (h[s.downcase] ||= []) << [s, d, ut.to_i, { "d" => :decoder, "e" => :encoder }[ut[-1]] || :converter]
        end
        h
      end
    end

    def self.__entry(s, d) = (__tab[s.downcase] || []).find { |r| r[1].casecmp?(d) }

    # transcode_search_path: breadth first over the table, neighbours in registration order
    def self.__search(s, d)
      return nil if s.casecmp?(d)
      tab = __tab
      visited = { s.downcase => nil }
      q = [s]
      found = false
      until q.empty?
        e = q.shift
        t2 = tab[e.downcase] or next
        if t2.any? { |r| r[1].casecmp?(d) }
          visited[d.downcase] = e; found = true
          break
        end
        t2.each do |r|
          k = r[1].downcase
          next if visited.key?(k)
          visited[k] = e; q << r[1]
        end
      end
      return nil unless found
      path = []
      enc = d
      while (prev = visited[enc.downcase])
        path.unshift(__entry(prev, enc))
        enc = prev
      end
      path
    end

    # One transcoder of the chain (rb_transcoding + its rb_econv_elem_t output buffer).
    class Elem__
      attr_reader :src, :dst, :unit, :type, :deco
      attr_accessor :obuf, :last_result, :rec, :ra, :rbuf

      def initialize(rec)
        @src, @dst, @unit, @type = rec
        @deco = @src.empty?
        @impl = Converter.__impl(@src, @dst)
        @finish = %i[iso_enc cp_enc mac_dec universal_newline lf_newline xml_attr_quote].include?(@impl)
        @st = 0
        @pos = :top
        @chr = "".b; @rec = 0; @ra = 0; @rbuf = "".b
        @wbuf = "".b; @woff = 0; @wnext = :top
        @obuf = "".b
        @last_result = :source_buffer_empty
      end

      def ==(o) = o.is_a?(Elem__) && o.src == @src && o.dst == @dst

      def __susp(res, ip, ra = 0)
        @rbuf = @chr; @rec = @chr.bytesize - ra; @ra = ra
        [res, ip]
      end

      # transcode_restartable: the read-again bytes of the last error go first
      def run(ib, ip, istop, ob, olim, opt)
        if @ra > 0
          rab = @rbuf.byteslice(@rec, @ra)
          @ra = 0
          res, rp = run0(rab, 0, rab.bytesize, ob, olim, opt | PARTIAL_INPUT)
          if res != :source_buffer_empty
            rest = rab.byteslice(rp, rab.bytesize - rp)
            @rbuf = @rbuf.byteslice(0, @rec + @ra) + rest
            @ra += rest.bytesize
            return [res, ip]
          end
        end
        run0(ib, ip, istop, ob, olim, opt)
      end

      # transcode_restartable0, the resume labels as @pos
      def run0(ib, ip, istop, ob, olim, opt)
        partial = (opt & PARTIAL_INPUT) != 0
        after = (opt & AFTER_OUTPUT) != 0
        o0 = ob.bytesize
        while true
          case @pos
          when :top
            @chr = "".b
            @pos = :top2
            return __susp(:after_output, ip) if after && ob.bytesize != o0
          when :top2
            if ip >= istop
              unless partial
                @pos = :fin
                next
              end
              @pos = :top
              return __susp(:source_buffer_empty, ip)
            end
            @chr << ib.byteslice(ip, 1); ip += 1
            @pos = :classify
          when :classify
            r = classify
            if r.nil?
              @pos = :more
              return __susp(:after_output, ip) if after && ob.bytesize != o0
            elsif r == false
              @pos = :inv
            elsif r == true
              @pos = :top
              return __susp(:undefined_conversion, ip)
            else
              @wbuf = r; @woff = 0; @wnext = :top; @pos = :write
            end
          when :more
            if ip >= istop
              unless partial
                @pos = :top
                return __susp(:incomplete_input, ip)
              end
              return __susp(:source_buffer_empty, ip)
            end
            @chr << ib.byteslice(ip, 1); ip += 1
            @pos = :classify
          when :inv
            n = @chr.bytesize
            if n > @unit
              ra = n - ((n - 1) / @unit) * @unit
              @pos = :top
              return __susp(:invalid_byte_sequence, ip, ra)
            end
            @pos = :inv2
            return __susp(:after_output, ip) if n < @unit && after && ob.bytesize != o0
          when :inv2
            if partial && @chr.bytesize + (istop - ip) < @unit
              @chr << ib.byteslice(ip, istop - ip); ip = istop
              return __susp(:source_buffer_empty, ip)
            end
            k = @unit - @chr.bytesize
            k = istop - ip if istop - ip < k
            @chr << ib.byteslice(ip, k); ip += k
            @pos = :top
            return __susp(:invalid_byte_sequence, ip)
          when :write
            rem = @wbuf.bytesize - @woff
            if rem > 0
              room = olim ? olim - ob.bytesize : rem
              room = rem if room > rem
              if room > 0
                ob << @wbuf.byteslice(@woff, room); @woff += room
              end
              return __susp(:destination_buffer_full, ip) if room < rem
            end
            @pos = @wnext
          when :fin
            if @finish
              return __susp(:destination_buffer_full, ip) if olim && ob.bytesize >= olim
              @wbuf = finish_output; @woff = 0
            else
              @wbuf = "".b; @woff = 0
            end
            @wnext = :done; @pos = :write
          else
            return __susp(:finished, ip)
          end
        end
      end

      # nil: a valid prefix   false: invalid   true: undefined   String: the output of one character
      def classify
        c = @chr
        b = c.getbyte(c.bytesize - 1)
        case @impl
        when :table then __tc_char(@src, @dst, c)
        when :iso_dec then __iso_dec(c, b)
        when :cp_dec then __cp_dec(c, b)
        when :bom_enc                                   # big-endian, the BOM before the first character
          r = __tc_char("UTF-8", @dst == "UTF-16" ? "UTF-16BE" : "UTF-32BE", c)
          return r unless r.is_a?(String)
          return r if @st == 1
          @st = 1
          (@dst == "UTF-16" ? "\xFE\xFF" : "\x00\x00\xFE\xFF").b + r
        when :bom_dec                                   # the BOM picks the byte order
          w = @src == "UTF-16" ? 2 : 4
          if @st == 0
            return nil if c.bytesize < w
            be = w == 2 ? "\xFE\xFF".b : "\x00\x00\xFE\xFF".b
            le = w == 2 ? "\xFF\xFE".b : "\xFF\xFE\x00\x00".b
            return false unless c.b == be || c.b == le
            @st = c.b == be ? 1 : 2
            return "".b
          end
          __tc_char("#{@src}#{@st == 1 ? "BE" : "LE"}", "UTF-8", c)
        when :mac_dec                                   # the last character waits: the next may compose into it (utf8_mac)
          r = __tc_char(@src, @dst, c)
          return r unless r.is_a?(String)
          cp = r.unpack1("U")
          if @mac && (k = __u8mac_compose(@mac, cp))
            @mac = k
            return "".b
          end
          o = @mac ? [@mac].pack("U").b : "".b
          @mac = cp
          o
        when :iso_enc, :cp_enc
          @dst.casecmp?("CP50220") ? __cp50220(c, b) : __jis_char(c, b)
        when :sl2euc
          b0 = c.getbyte(0)
          if b0 <= 0x7f && b0 != 0x0e && b0 != 0x0f && b0 != 0x1b then c.dup
          elsif b0 == 0x90 || b0 == 0x92
            return false unless c.bytesize == 1 || (b >= 0xa1 && b <= 0xfe)
            return nil if c.bytesize < 3
            c.byteslice(1, 2)
          else false
          end
        when :euc2sl
          b0 = c.getbyte(0)
          if b0 == 0x0e || b0 == 0x0f || b0 == 0x1b then true
          elsif b0 <= 0x7f then c.dup
          elsif b0 >= 0xa1 && b0 <= 0xfe
            return false unless c.bytesize == 1 || (b >= 0xa1 && b <= 0xfe)
            c.bytesize < 2 ? nil : "\x92".b + c
          elsif b0 == 0x8e || b0 == 0x8f
            return false unless c.bytesize == 1 || (b >= 0xa1 && b <= 0xfe)
            c.bytesize < (b0 == 0x8e ? 2 : 3) ? nil : true
          else false
          end
        when :universal_newline, :lf_newline
          if b == 0x0a
            @st = 0
            "\n".b
          else
            o = @st == 1 ? "\n".b : "".b
            if b == 0x0d then @st = 1
            else
              o << c; @st = 0
            end
            o
          end
        when :crlf_newline then b == 0x0a ? "\r\n".b : c.dup
        when :cr_newline then b == 0x0a ? "\r".b : c.dup
        when :xml_text_escape then XML_TEXT__[b] || c.dup
        when :xml_attr_content_escape then XML_ATTR__[b] || c.dup
        when :amp_escape then b == 0x26 ? "&amp;".b : c.dup
        when :xml_attr_quote
          o = @st == 0 ? "\"".b : "".b
          @st = 1
          o << c
        else false
        end
      end
      XML_TEXT__ = { 0x26 => "&amp;".b, 0x3c => "&lt;".b, 0x3e => "&gt;".b }.freeze
      XML_ATTR__ = XML_TEXT__.merge(0x22 => "&quot;".b, 0x27 => "&apos;".b).freeze

      # iso2022jp_decoder: ESC sequences switch G0; in JIS X 0208 two bytes 21-7E become 0x92/0x90 + EUC-JP
      def __iso_dec(c, b)
        b0 = c.getbyte(0)
        return __jis_esc(c, b, false) if b0 == 0x1b
        return false if b0 == 0x0e || b0 == 0x0f || b0 >= 0x80
        if c.bytesize == 1
          return c.dup if @st == 0
          return (b0 >= 0x21 && b0 <= 0x7e) ? nil : false
        end
        return false unless b >= 0x21 && b <= 0x7e
        [@st == 1 ? 0x90 : 0x92, b0 | 0x80, b | 0x80].pack("C*")
      end

      # cp50221_decoder: as above plus SO/SI and JIS X 0201 katakana, out to CP51932 (EUC)
      def __cp_dec(c, b)
        b0 = c.getbyte(0)
        return __jis_esc(c, b, true) if b0 == 0x1b
        if b0 == 0x0e || b0 == 0x0f
          @st = b0 == 0x0e ? 3 : 0
          return "".b
        end
        return false unless b0 <= 0x92 || (b0 >= 0xa1 && b0 <= 0xdf)
        if c.bytesize == 1
          case @st
          when 0 then return (b0 >= 0xa1 && b0 <= 0xdf) ? [0x8e, b0 | 0x80].pack("C*") : c.dup
          when 3
            k = b0 & 0x7f
            return (k >= 0x21 && k <= 0x5f) ? [0x8e, b0 | 0x80].pack("C*") : false
          when 1 then return ((b0 >= 0x21 && b0 <= 0x28) || (b0 >= 0x30 && b0 <= 0x74)) ? nil : false
          else
            return ((b0 >= 0x21 && b0 <= 0x28) || b0 == 0x2d || (b0 >= 0x30 && b0 <= 0x74) || (b0 >= 0x79 && b0 <= 0x7c)) ? nil : false
          end
        end
        return false unless b >= 0x21 && b <= 0x7e
        [b0 | 0x80, b | 0x80].pack("C*")
      end

      def __jis_esc(c, b, kana)
        return nil if c.bytesize == 1
        b1 = c.getbyte(1)
        return (b1 == 0x28 || b1 == 0x24) ? nil : false if c.bytesize == 2
        if b1 == 0x28 && (b == 0x42 || b == 0x4a) then @st = 0
        elsif kana && b1 == 0x28 && b == 0x49 then @st = 3
        elsif b1 == 0x24 && (b == 0x40 || b == 0x42) then @st = b == 0x40 ? 1 : 2
        else return false
        end
        "".b
      end

      # One character of the CP51932 → ISO-2022-JP / CP50221 encoders (fun_so_iso2022jp_encoder / cp5022x)
      def __jis_char(c, b)
        b0 = c.getbyte(0)
        if c.bytesize == 1 && b0 <= 0x7f && b0 != 0x0e && b0 != 0x0f && b0 != 0x1b
          __jis_state(0) + c
        elsif @impl == :iso_enc && (b0 == 0x90 || b0 == 0x92)
          return false unless c.bytesize == 1 || (b >= 0xa1 && b <= 0xfe)
          return nil if c.bytesize < 3
          __jis_state(b0 == 0x90 ? 1 : 2) + [c.getbyte(1) & 0x7f, b & 0x7f].pack("C*")
        elsif @impl == :cp_enc && b0 >= 0xa1 && b0 <= 0xfe
          return false unless c.bytesize == 1 || (b >= 0xa1 && b <= 0xfe)
          return nil if c.bytesize < 2
          __jis_state(2) + [b0 & 0x7f, b & 0x7f].pack("C*")
        elsif @impl == :cp_enc && b0 == 0x8e
          return nil if c.bytesize < 2
          return false unless b >= 0xa1 && b <= 0xfe
          __jis_state(3) + [b & 0x7f].pack("C*")
        elsif @impl == :cp_enc && (b0 == 0x0e || b0 == 0x0f || b0 == 0x1b)
          true
        else
          false
        end
      end

      # JIS X 0201 katakana → JIS X 0208 (CRuby iso2022.trans tbl0208), for CP50220
      KANA0208__ = "!#!V!W!\"!&%r%!%#%%%'%)%c%e%g%C!<%\"%$%&%(%*%+%-%/%1%3%5%7%9%;%=%?%A%D%F%H%J%K%L%M%N%O%R%U%X%[%^%_%`%a%b%d%f%h%i%j%k%l%m%o%s!+!,".b.freeze

      # fun_so_cp50220_encoder: half-width katakana go out full-width; one that a sound mark may follow is held
      def __cp50220(c, b)
        b0 = c.getbyte(0)
        if @held
          return nil if b0 == 0x8e && c.bytesize < 2
          h = @held; @held = nil
          k = KANA0208__.byteslice((h - 0xa1) * 2, 2)
          o = __jis_state(2) + k.byteslice(0, 1)
          if b0 == 0x8e && c.bytesize == 2 && (b == 0xde || (b == 0xdf && h >= 0xca && h <= 0xce))
            return o + (k.getbyte(1) + (b == 0xde ? 1 : 2)).chr
          end
          o << k.byteslice(1, 1)
          r = __cp50220(c, b)
          return r.is_a?(String) ? o + r : r
        end
        return __jis_char(c, b) unless b0 == 0x8e
        return nil if c.bytesize < 2
        return false unless b >= 0xa1 && b <= 0xfe
        return __jis_state(3) + (b & 0x7f).chr if b > 0xdf
        if (b >= 0xb6 && b <= 0xc4) || (b >= 0xca && b <= 0xce)
          @held = b
          return "".b
        end
        __jis_state(2) + KANA0208__.byteslice((b - 0xa1) * 2, 2)
      end

      def __jis_state(n)
        return "".b if @st == n
        @st = n
        { 0 => "\e(B", 1 => "\e$@", 2 => "\e$B", 3 => "\e(I" }[n].b
      end

      def finish_output
        case @impl
        when :iso_enc, :cp_enc
          o = "".b
          if @held                                          # finish_cp50220_encoder
            o << __jis_state(2) << KANA0208__.byteslice((@held - 0xa1) * 2, 2); @held = nil
          end
          o << __jis_state(0)
        when :mac_dec
          o = @mac ? [@mac].pack("U").b : "".b
          @mac = nil
          o
        when :universal_newline, :lf_newline
          o = @st == 1 ? "\n".b : "".b
          @st = 0
          o
        when :xml_attr_quote
          o = @st == 0 ? "\"\"".b : "\"".b
          @st = 0
          o
        else "".b
        end
      end
    end

    def self.__impl(s, d)
      return d.to_sym if s.empty?
      case [s.downcase, d.downcase]
      when ["iso-2022-jp", "stateless-iso-2022-jp"] then :iso_dec
      when ["stateless-iso-2022-jp", "iso-2022-jp"] then :iso_enc
      when ["stateless-iso-2022-jp", "euc-jp"] then :sl2euc
      when ["euc-jp", "stateless-iso-2022-jp"] then :euc2sl
      when ["cp50220", "cp51932"], ["cp50221", "cp51932"] then :cp_dec
      when ["cp51932", "cp50220"], ["cp51932", "cp50221"] then :cp_enc
      when ["utf-8", "utf-16"], ["utf-8", "utf-32"] then :bom_enc
      when ["utf-16", "utf-8"], ["utf-32", "utf-8"] then :bom_dec
      when ["utf8-mac", "utf-8"] then :mac_dec
      else (__transcodable?(s) && __transcodable?(d)) ? :table : nil
      end
    end

    def self.__int(v)
      return v if v.is_a?(Integer)
      raise TypeError, "no implicit conversion of #{Kernel.__cname(v)} into Integer" unless v.respond_to?(:to_int)
      v.to_int
    end

    def self.__strval(v)
      return v if String === v
      raise TypeError, "no implicit conversion of #{Kernel.__cname(v)} into String" unless Kernel.__resp(v, :to_str, true)
      r = v.to_str
      raise TypeError, "can't convert #{Kernel.__cname(v)} into String (#{Kernel.__cname(v)}#to_str gives #{Kernel.__cname(r)})" unless String === r
      r
    end

    # rb_to_encoding_index + StringValue: [name, Encoding or nil]
    def self.__encarg(v)
      return [v.name, v] if v.is_a?(Encoding)
      n = __strval(v)
      raise ArgumentError, "string contains null byte" if n.encoding.ascii_compatible? && n.include?("\0")   # StringValueCStr
      e = Encoding.__find_or_nil(n)
      e ? [e.name, e] : [n, nil]
    end

    DECORATOR_NAMES__ = [[XML_TEXT_DECORATOR, "xml_text_escape"], [XML_ATTR_CONTENT_DECORATOR, "xml_attr_content_escape"],
                         [XML_ATTR_QUOTE_DECORATOR, "xml_attr_quote"], [CRLF_NEWLINE_DECORATOR, "crlf_newline"],
                         [CR_NEWLINE_DECORATOR, "cr_newline"], [LF_NEWLINE_DECORATOR, "lf_newline"],
                         [UNIVERSAL_NEWLINE_DECORATOR, "universal_newline"]].freeze
    def self.__decorators(flags)
      return nil unless [0, UNIVERSAL_NEWLINE_DECORATOR, CRLF_NEWLINE_DECORATOR, CR_NEWLINE_DECORATOR,
                         LF_NEWLINE_DECORATOR].include?(flags & NEWLINE_MASK__)
      return nil if (flags & XML_TEXT_DECORATOR) != 0 && (flags & XML_ATTR_CONTENT_DECORATOR) != 0
      DECORATOR_NAMES__.select { |f, _| (flags & f) != 0 }.map(&:last)
    end

    # econv_opts + rb_econv_prepare_options: [flags, replacement or nil]
    def self.__opts(opt, flags = 0)
      v = opt[:invalid]
      if v == :replace then flags |= INVALID_REPLACE
      elsif !v.nil? then raise ArgumentError, "unknown value for invalid character option"
      end
      v = opt[:undef]
      if v == :replace then flags |= UNDEF_REPLACE
      elsif !v.nil? then raise ArgumentError, "unknown value for undefined character option"
      end
      flags |= UNDEF_REPLACE if !opt[:replace].nil? && (flags & INVALID_REPLACE) == 0
      v = opt[:xml]
      unless v.nil?
        if v == :text then flags |= XML_TEXT_DECORATOR | UNDEF_HEX_CHARREF
        elsif v == :attr then flags |= XML_ATTR_CONTENT_DECORATOR | XML_ATTR_QUOTE_DECORATOR | UNDEF_HEX_CHARREF
        elsif v.is_a?(Symbol) then raise ArgumentError, "unexpected value for xml option: #{v}"
        else raise ArgumentError, "unexpected value for xml option"
        end
      end
      nl = 0
      v = opt[:newline]
      unless v.nil?
        nl = 2
        flags &= ~NEWLINE_MASK__
        case v
        when :universal then flags |= UNIVERSAL_NEWLINE_DECORATOR
        when :crlf then flags |= CRLF_NEWLINE_DECORATOR
        when :cr then flags |= CR_NEWLINE_DECORATOR
        when :lf then flags |= LF_NEWLINE_DECORATOR
        else raise ArgumentError, v.is_a?(Symbol) ? "unexpected value for newline option: #{v}" : "unexpected value for newline option"
        end
      end
      set = 0
      [[:universal_newline, UNIVERSAL_NEWLINE_DECORATOR], [:crlf_newline, CRLF_NEWLINE_DECORATOR],
       [:cr_newline, CR_NEWLINE_DECORATOR], [:lf_newline, LF_NEWLINE_DECORATOR]].each do |k, f|
        v = opt[k]
        set |= f if v
        nl |= 1 unless v.nil?
      end
      if nl == 1
        flags = (flags & ~NEWLINE_MASK__) | set
      elsif nl == 3
        warn ":newline option precedes other newline options" if $VERBOSE
      end
      repl = opt[:replace]
      unless repl.nil?
        repl = __strval(repl)
        unless repl.valid_encoding?
          raise ArgumentError, "replacement string is broken: #{repl.dump} as #{repl.encoding}"
        end
      end
      [flags, repl]
    end

    def self.__description(s, d, flags)
      m = +""
      has = false
      if !s.empty? || !d.empty?
        m << (s.empty? ? d : d.empty? ? s : "#{s} to #{d}")
        has = true
      end
      names = [[UNIVERSAL_NEWLINE_DECORATOR, "universal_newline"], [CRLF_NEWLINE_DECORATOR, "crlf_newline"],
               [CR_NEWLINE_DECORATOR, "cr_newline"], [LF_NEWLINE_DECORATOR, "lf_newline"],
               [XML_TEXT_DECORATOR, "xml_text"], [XML_ATTR_CONTENT_DECORATOR, "xml_attr_content"],
               [XML_ATTR_QUOTE_DECORATOR, "xml_attr_quote"]].select { |f, _| (flags & f) != 0 }.map(&:last)
      unless names.empty?
        m << " with " if has
        m << names.join(",")
        has = true
      end
      m << "no-conversion" unless has
      m
    end

    def self.__not_found(s, d, flags)
      Encoding::ConverterNotFoundError.new("code converter not found (#{__description(s, d, flags)})")
    end

    # rb_econv_open: nil when there is no path (or koruby cannot run one of its transcoders)
    def self.__open(s, d, flags, ec = allocate)
      decos = __decorators(flags) or return nil
      if s.empty? && d.empty?
        path = []
      else
        path = __search(s, d) or return nil
      end
      ec.__setup(path, s, d, flags & ERROR_HANDLER_MASK__)
      decos.each { |n| ec.__decorate_at_last(n) or return nil }
      ec.__add_flags(flags & ~ERROR_HANDLER_MASK__)
      ec.__runnable? ? ec : nil
    end

    def __setup(path, s, d, flags)
      @elems = path.map { |r| Elem__.new(r) }
      @src_name = s; @dst_name = d; @flags = flags
      @num_finished = 0
      @in_buf = nil
      @started = false
      @replacement = nil; @repl_enc = nil
      @le = nil; @le_result = :source_buffer_empty
      @source_encoding = nil; @destination_encoding = nil
    end
    def __add_flags(f) = (@flags |= f)
    def __runnable? = @elems.all? { |e| !e.instance_variable_get(:@impl).nil? }
    def __set_encodings(se, de) = (@source_encoding = se; @destination_encoding = de)

    def __last_tc = @elems.reverse_each.find { |e| !e.deco }

    def __add_at(rec, i)
      return false if @started || rec.nil?
      @elems.insert(i, Elem__.new(rec))
      true
    end

    def __decorate_at_last(name)
      rec = Converter.__entry("", name)
      return __add_at(rec, 0) if @elems.empty?
      t = @elems[-1]
      return __add_at(rec, @elems.size - 1) if !t.deco && t.type == :encoder
      __add_at(rec, @elems.size)
    end

    def initialize(*args, **opt)
      raise TypeError, "already initialized" if defined?(@elems) && @elems
      if args.size == 1 && opt.empty? && (cp = Array.try_convert(args[0]))
        __init_by_convpath(cp)
        return
      end
      raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 2..3)" unless args.size == 2 || args.size == 3
      sv, dv, fv = args
      if !fv.nil?
        raise ArgumentError, "wrong number of arguments (given #{args.size + 1}, expected 2..3)" unless opt.empty?
        flags = Converter.__int(fv); repl = nil
      elsif !opt.empty?
        flags, repl = Converter.__opts(opt)
      else
        flags = 0; repl = nil
      end
      s, se = Converter.__encarg(sv)
      d, de = Converter.__encarg(dv)
      ec = Converter.__open(s, d, flags, self)
      raise Converter.__not_found(s, d, flags) if ec.nil? || (repl && !__set_replacement(repl.b, repl.encoding.name))
      unless s.empty?
        se ||= Encoding.__find_or_nil(s)
        de ||= Encoding.__find_or_nil(d)
      end
      @source_encoding = se; @destination_encoding = de
    end

    def __init_by_convpath(cp)
      __setup([], "", "", 0)
      first = true
      se = de = nil
      cp.each do |elt|
        pair = Array.try_convert(elt)
        if pair
          raise ArgumentError, "not a 2-element array in convpath" unless pair.size == 2
          s, sx = Converter.__encarg(pair[0])
          d, dx = Converter.__encarg(pair[1])
          path = Converter.__search(s, d)
          raise ArgumentError, "adding conversion failed: #{s} to #{d}" if path.nil?
          j = @elems.size
          path.each { |r| __add_at(r, @elems.size) or raise ArgumentError, "adding conversion failed: #{s} to #{d}" }
          if first
            first = false
            se = sx
            @src_name = @elems[j].src
          end
          de = dx
          @dst_name = @elems[-1].dst
        else
          n = Converter.__strval(elt)
          raise ArgumentError, "decoration failed: #{n}" unless __add_at(Converter.__entry("", n), @elems.size)
        end
      end
      raise Converter.__not_found(@src_name, @dst_name, 0) unless __runnable?
      @source_encoding = se; @destination_encoding = de
    end

    attr_reader :source_encoding, :destination_encoding

    # the transcoders are registered as WINDOWS-* / MAC* (as in the error messages)
    def inspect
      return "#<#{self.class}: uninitialized>" if @src_name.nil?   # allocate without initialize
      "#<#{self.class}: #{Converter.__description(*[@src_name, @dst_name].map { |n| n.match?(/\A(?:Windows-(?!31J)|mac)/) ? n.upcase : n }, @flags)}>"
    end

    def convpath
      @elems.map { |e| e.deco ? e.dst.dup : [Encoding.find(e.src), Encoding.find(e.dst)] }
    end

    def ==(o)
      return nil unless o.is_a?(Converter)
      @src_name == o.instance_variable_get(:@src_name) && @dst_name == o.instance_variable_get(:@dst_name) &&
        @flags == o.instance_variable_get(:@flags) && @replacement == o.instance_variable_get(:@replacement) &&
        @repl_enc == o.instance_variable_get(:@repl_enc) && @elems == o.instance_variable_get(:@elems)
    end

    def self.search_convpath(sv, dv, flags = nil, **opt)
      if !flags.nil?
        raise ArgumentError, "wrong number of arguments (given 4, expected 2..3)" unless opt.empty?
        flags = __int(flags)
      elsif !opt.empty?
        flags, _ = __opts(opt)
      else
        flags = 0
      end
      s, _ = __encarg(sv)
      d, _ = __encarg(dv)
      path = __search(s, d)
      decos = __decorators(flags)
      raise __not_found(s, d, flags) if path.nil? || decos.nil?
      cp = path.map { |r| r[0].empty? ? r[1].dup : [Encoding.find(r[0]), Encoding.find(r[1])] }
      unless decos.empty?
        last = path[-1]
        tail = (last && !last[0].empty? && last[3] == :encoder) ? [cp.pop] : []
        cp = cp + decos + tail
      end
      cp
    end

    def self.asciicompat_encoding(enc)
      n = enc.is_a?(Encoding) ? enc.name : (__strval(enc) rescue (return nil))
      t2 = __tab[n.downcase] or return nil
      return nil unless t2.size == 1
      r = t2[0]
      return nil if r[0].empty? || r[3] != :decoder
      Encoding.__find_or_nil(r[1])
    end

    # --- the engine (rb_econv_convert and below); inp = [bytes, pos, stop], outp = [bytes, limit or nil]

    def __sweep(inp, outp, flags, start)
      n = @elems.size
      try = true
      while try
        try = false
        i = start
        while i < n
          te = @elems[i]
          prev = i == 0 ? nil : @elems[i - 1]
          if prev
            ib = prev.obuf; ip = 0; is = ib.bytesize
          else
            ib, ip, is = inp
          end
          if i == n - 1
            ob, olim = outp
          else
            ob = te.obuf; olim = 4096
          end
          f = flags
          f |= PARTIAL_INPUT if @num_finished != i
          if i == 0 && (flags & AFTER_OUTPUT) != 0
            start = 1
            flags &= ~AFTER_OUTPUT
          end
          f &= ~AFTER_OUTPUT if i != 0
          ol = ob.bytesize
          res, nip = te.run(ib, ip, is, ob, olim, f)
          try = true if nip != ip || ob.bytesize != ol
          if prev
            prev.obuf = ib.byteslice(nip, ib.bytesize - nip) if nip > 0
          else
            inp[1] = nip
          end
          te.last_result = res
          case res
          when :invalid_byte_sequence, :incomplete_input, :undefined_conversion, :after_output then return i
          when :finished then @num_finished = i + 1
          end
          i += 1
        end
      end
      -1
    end

    def __trans_conv(inp, outp, flags)
      inp ||= ["".b, 0, 0]
      outp ||= ["".b, 0]
      n = @elems.size
      @elems[0].last_result = :source_buffer_empty if @elems[0].last_result == :after_output
      sweep_start = nil
      (n - 1).downto(0) do |i|
        if %i[invalid_byte_sequence incomplete_input undefined_conversion after_output finished].include?(@elems[i].last_result)
          sweep_start = i + 1
          break
        end
      end
      if sweep_start.nil?
        if @elems[n - 1].last_result == :destination_buffer_full && (flags & AFTER_OUTPUT) != 0
          res, pos = __trans_conv(nil, outp, (flags & ~AFTER_OUTPUT) | PARTIAL_INPUT)
          return [res == :source_buffer_empty ? :after_output : res, pos]
        end
        sweep_start = 0
      end
      while true
        nr = __sweep(inp, outp, flags, sweep_start)
        sweep_start = nr + 1
        break if nr == -1 || nr == n - 1
      end
      (n - 1).downto(0) do |i|
        res = @elems[i].last_result
        next if res == :source_buffer_empty
        @elems[i].last_result = :source_buffer_empty if %i[invalid_byte_sequence incomplete_input undefined_conversion after_output].include?(res)
        return [res, i]
      end
      [:source_buffer_empty, -1]
    end

    def __convert0(inp, outp, flags)
      @le = nil
      ob, olim = outp
      after = (flags & AFTER_OUTPUT) != 0
      if @elems.empty?
        if @in_buf && !@in_buf.empty?
          room = olim ? olim - ob.bytesize : @in_buf.bytesize
          if room < @in_buf.bytesize
            ob << @in_buf.byteslice(0, room); @in_buf = @in_buf.byteslice(room, @in_buf.bytesize - room)
            return @le_result = :destination_buffer_full
          end
          ob << @in_buf; @in_buf = "".b
          return @le_result = :after_output if after
        end
        ib, ip, is = inp
        len = is - ip
        len = olim - ob.bytesize if olim && olim - ob.bytesize < len
        if len > 0 && after
          ob << ib.byteslice(ip, 1); inp[1] = ip + 1
          return @le_result = :after_output
        end
        ob << ib.byteslice(ip, len); inp[1] = ip + len
        return @le_result = (inp[1] != is ? :destination_buffer_full : (flags & PARTIAL_INPUT) != 0 ? :source_buffer_empty : :finished)
      end
      last = @elems[-1]
      has_output = false
      unless last.obuf.empty?
        data = last.obuf
        room = olim ? olim - ob.bytesize : data.bytesize
        if room < data.bytesize
          ob << data.byteslice(0, room); last.obuf = data.byteslice(room, data.bytesize - room)
          return @le_result = :destination_buffer_full
        end
        ob << data; last.obuf = "".b
        has_output = true
      end
      res = pos = nil
      if @in_buf && !@in_buf.empty?
        ibp = [@in_buf, 0, @in_buf.bytesize]
        res, pos = __trans_conv(ibp, outp, (flags & ~AFTER_OUTPUT) | PARTIAL_INPUT)
        @in_buf = @in_buf.byteslice(ibp[1], @in_buf.bytesize - ibp[1])
        return __gotresult(res, pos) if res != :source_buffer_empty
      end
      if has_output && after && inp[1] != inp[2]
        cut = [inp[0], inp[1], inp[1]]
        res, pos = __trans_conv(cut, outp, flags)
        inp[1] = cut[1]
        res = :after_output if res == :source_buffer_empty
      elsif after || @elems.size == 1
        res, pos = __trans_conv(inp, outp, flags)
      else
        flags |= AFTER_OUTPUT
        begin
          res, pos = __trans_conv(inp, outp, flags)
        end while res == :after_output
      end
      __gotresult(res, pos)
    end

    def __gotresult(res, pos)
      @le_result = res
      if %i[invalid_byte_sequence incomplete_input undefined_conversion].include?(res)
        tc = @elems[pos]
        @le = [tc.src, tc.dst, tc.rbuf.byteslice(0, tc.rec), tc.rbuf.byteslice(tc.rec, tc.ra)]
      end
      res
    end

    def __convert(inp, outp, flags)
      @started = true
      while true
        ret = __convert0(inp, outp, flags)
        if (ret == :invalid_byte_sequence || ret == :incomplete_input) && (@flags & INVALID_MASK) == INVALID_REPLACE
          next if __output_replacement
        end
        if ret == :undefined_conversion
          case @flags & UNDEF_MASK
          when UNDEF_REPLACE then next if __output_replacement
          when UNDEF_HEX_CHARREF then next if __output_hex_charref
          end
        end
        return ret
      end
    end

    def __insert_enc
      tc = __last_tc
      return "" if tc.nil?
      tc.type == :encoder ? tc.src : tc.dst
    end

    # allocate_converted_string: nil unless the whole string converts
    def self.__conv_all(s, d, bytes)
      ec = __open(s, d, 0) or return nil
      out = "".b
      ec.__convert([bytes.b, 0, bytes.bytesize], [out, nil], 0) == :finished ? out : nil
    end

    def __insert_output(bytes, enc)
      @started = true
      return true if bytes.empty?
      ie = __insert_enc
      ins = ie.casecmp?(enc) ? bytes.b : Converter.__conv_all(enc, ie, bytes)
      return false if ins.nil?
      if @elems.empty?
        @in_buf = (@in_buf || "".b) + ins
      elsif (tc = @elems[-1]).type == :encoder
        tail = tc.ra > 0 ? tc.rbuf.byteslice(tc.rec, tc.ra) : "".b
        tc.ra = 0
        if @elems.size == 1
          @in_buf = (@in_buf || "".b) + ins + tail
        else
          @elems[-2].obuf = @elems[-2].obuf + ins + tail
        end
      else
        @elems[-1].obuf = @elems[-1].obuf + ins
      end
      true
    end

    def __make_replacement
      return if @replacement
      ie = __insert_enc
      if ie.empty?
        @replacement = "?".b; @repl_enc = ""
      elsif ie.casecmp?("UTF-8")
        @replacement = "\xEF\xBF\xBD".b; @repl_enc = "UTF-8"
      else
        @replacement = "?".b; @repl_enc = "US-ASCII"
      end
    end

    def __set_replacement(bytes, enc)
      ie = __insert_enc
      if ie.empty? || ie.casecmp?(enc)
        @replacement = bytes.b; @repl_enc = enc
      else
        r = Converter.__conv_all(enc, ie, bytes) or return false
        @replacement = r; @repl_enc = ie
      end
      true
    end

    def __output_replacement
      __make_replacement
      __insert_output(@replacement, @repl_enc)
    end

    def __output_hex_charref
      src, _, bytes, _ = @le
      utf = src.casecmp?("UTF-32BE") ? bytes : Converter.__conv_all(src, "UTF-32BE", bytes)
      return false if utf.nil? || utf.bytesize % 4 != 0
      utf.unpack("N*").each { |u| return false unless __insert_output(format("&#x%X;", u).b, "US-ASCII") }
      true
    end

    def __exception
      return nil if @le.nil?
      src, dst, bytes, again = @le
      if @le_result == :undefined_conversion
        dumped = nil
        if src == "UTF-8"
          u = bytes.dup.force_encoding(Encoding::UTF_8)
          dumped = format("U+%04X", u.ord) if u.valid_encoding? && u.length == 1
        end
        dumped ||= bytes.dump
        if src.casecmp?(@src_name) && dst.casecmp?(@dst_name)
          msg = "#{dumped} from #{src} to #{dst}"
        else
          first = @elems.find { |e| !e.deco }
          msg = "#{dumped} to #{dst} in conversion from #{first ? first.src : @src_name}"
          @elems.each { |e| msg << " to #{e.dst}" unless e.deco }
        end
        ch = bytes.dup
        se = Encoding.__find_or_nil(src)
        ch.force_encoding(se) if se
        return Encoding::UndefinedConversionError.new(msg).__set_info(src, dst, ch)
      end
      incomplete = @le_result == :incomplete_input
      msg = if incomplete then "incomplete #{bytes.dump} on #{src}"
            elsif !again.empty? then "#{bytes.dump} followed by #{again.dump} on #{src}"
            else "#{bytes.dump} on #{src}"
            end
      Encoding::InvalidByteSequenceError.new(msg).__set_info(src, dst, bytes.b, incomplete ? nil : again.b, incomplete)
    end

    def primitive_convert(src, dst, off = nil, size = nil, flags = nil, **opt)
      if !flags.nil?
        raise ArgumentError, "wrong number of arguments (given 6, expected 2..5)" unless opt.empty?
        flags = Converter.__int(flags)
      elsif !opt.empty?
        flags = 0
        flags |= PARTIAL_INPUT if opt[:partial_input]
        flags |= AFTER_OUTPUT if opt[:after_output]
      else
        flags = 0
      end
      off = Converter.__int(off) unless off.nil?
      bsize = size.nil? ? nil : Converter.__int(size)
      dst = Converter.__strval(dst)
      src = Converter.__strval(src) unless src.nil?
      raise ArgumentError, "cannot convert into the source string" if src.equal?(dst)
      raise FrozenError.new("can't modify frozen String: #{dst.inspect}", receiver: dst) if dst.frozen?
      if bsize.nil?
        bsize = dst.bytesize < 32 ? 32 : dst.bytesize
        bsize = src.bytesize if src && bsize < src.bytesize
      end
      inp = src.nil? ? ["".b, 0, 0] : [src.b, 0, src.bytesize]
      ooff = off
      while true
        o = ooff.nil? ? dst.bytesize : ooff
        raise ArgumentError, "negative output_byteoffset" if o < 0
        raise ArgumentError, "output_byteoffset too big" if dst.bytesize < o
        raise ArgumentError, "negative output_bytesize" if bsize < 0
        ob = dst.b.byteslice(0, o)
        res = __convert(inp, [ob, o + bsize], flags)
        enc = dst.encoding
        dst.replace(ob); dst.force_encoding(enc)
        if size.nil? && res == :destination_buffer_full
          bsize *= 2
          ooff = nil
          next
        end
        break
      end
      unless src.nil?
        raise FrozenError.new("can't modify frozen String: #{src.inspect}", receiver: src) if src.frozen?
        if inp[1] > 0
          se = src.encoding
          src.replace(src.b.byteslice(inp[1], src.bytesize - inp[1])); src.force_encoding(se)
        end
      end
      dst.force_encoding(@destination_encoding) if @destination_encoding
      res
    end

    def convert(str)
      str = Converter.__strval(str)
      dst = +""
      ret = primitive_convert(str.dup, dst, nil, nil, PARTIAL_INPUT)
      raise __exception if %i[invalid_byte_sequence undefined_conversion incomplete_input].include?(ret)
      raise ArgumentError, "converter already finished" if ret == :finished
      dst
    end

    def finish
      dst = +""
      ret = primitive_convert(nil, dst, nil, nil, 0)
      raise __exception if %i[invalid_byte_sequence undefined_conversion incomplete_input].include?(ret)
      dst
    end

    def primitive_errinfo
      return [@le_result, nil, nil, nil, nil] if @le.nil?
      s, d, b, a = @le
      [@le_result, s.b, d.b, b.b, a.b]
    end

    def last_error = __exception

    def insert_output(str)
      str = Converter.__strval(str)
      ie = __insert_enc
      str = str.encode(ie) unless ie.empty?
      raise ArgumentError, "too big string" unless __insert_output(str.b, ie)
      nil
    end

    def putback(max = nil)
      e = @elems[0]
      able = e ? e.ra : 0
      n = nil.equal?(max) ? able : Kernel.__num2int(max)
      n = able if n > able
      r = n > 0 ? e.rbuf.byteslice(e.rec + e.ra - n, n) : "".b
      e.ra -= n if n > 0
      r.force_encoding(@source_encoding) if @source_encoding
      r
    end

    def replacement
      __make_replacement
      e = @repl_enc.empty? ? nil : Encoding.__find_or_nil(@repl_enc)
      r = @replacement.dup
      e ? r.force_encoding(e) : r
    end

    def replacement=(v)
      s = Converter.__strval(v)
      raise Encoding::UndefinedConversionError, "replacement character setup failed" unless __set_replacement(s.b, s.encoding.name)
      v
    end
  end
  class CompatibilityError < EncodingError; end
  class ConverterNotFoundError < EncodingError; end

  # The conversion-failure pair carries the transcoding stage that failed:
  # which encodings were in play and the offending character / bytes.
  class UndefinedConversionError < EncodingError
    def source_encoding_name = @__source_encoding_name
    def destination_encoding_name = @__destination_encoding_name
    def error_char = @__error_char
    def source_encoding = Encoding.find(@__source_encoding_name)
    def destination_encoding = Encoding.find(@__destination_encoding_name)
    def __set_info(src, dst, char)   # :nodoc:
      @__source_encoding_name = src
      @__destination_encoding_name = dst
      @__error_char = char
      self
    end
  end

  class InvalidByteSequenceError < EncodingError
    def source_encoding_name = @__source_encoding_name
    def destination_encoding_name = @__destination_encoding_name
    def error_bytes = @__error_bytes
    def readagain_bytes = @__readagain_bytes
    def source_encoding = Encoding.find(@__source_encoding_name)
    def destination_encoding = Encoding.find(@__destination_encoding_name)
    def incomplete_input? = @__incomplete_input.nil? ? nil : !!@__incomplete_input
    def __set_info(src, dst, errb, again, incomplete)   # :nodoc:
      @__source_encoding_name = src
      @__destination_encoding_name = dst
      @__error_bytes = errb
      @__readagain_bytes = (again.nil? || again.empty?) ? nil : again
      @__incomplete_input = incomplete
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
    # the message names the transcoders, which CRuby registers as WINDOWS-* / MAC*
    tc = ->(n) { n.match?(/\A(?:Windows-(?!31J)|mac)/) ? n.upcase : n }
    src = tc.(src); dst = tc.(dst); leg_dst = tc.(leg_dst)
    if src.upcase == "UTF-8" || dst.upcase == "UTF-8"
      "#{what} from #{src} to #{dst}"
    else
      "#{what} to #{leg_dst} in conversion from #{src} to UTF-8 to #{dst}"
    end
  end
  private :__undef_msg

  def __enc_arg(v)                            # Encoding / String / #to_str → name
    return nil if v.nil?
    return v.name if v.is_a?(Encoding)
    n = v
    unless v.is_a?(String)
      n = __enc_arg_to_str(v)
      n = __enc_arg_to_str(v) if Encoding.__find_or_nil(n).nil?   # enc_arg: rb_check_string_type, then StringValueCStr converts again
    end
    raise ArgumentError, "string contains null byte" if n.encoding.ascii_compatible? && n.include?("\0")   # StringValueCStr
    n
  end
  private :__enc_arg
  def __enc_arg_to_str(v)                     # rb_check_funcall: respond_to?(:to_str, true), private ok
    raise TypeError, "no implicit conversion of #{Kernel.__cname(v)} into String" unless v.respond_to?(:to_str, true)
    n = v.__send__(:to_str)
    raise TypeError, "can't convert #{Kernel.__cname(v)} into String (#{Kernel.__cname(v)}#to_str gives #{Kernel.__cname(n)})" unless n.is_a?(String)
    n
  end
  private :__enc_arg_to_str

  # UTF-16 / UTF-32 は BOM で endian を決める dummy encoding。具体的な
  # (BE/LE) 版に読み替えて変換し、出力側には BOM を付ける。
  BOM_DUMMY__ = { "UTF-16" => "UTF-16BE", "UTF-32" => "UTF-32BE" }.freeze
  BOM_BYTES__ = { "UTF-16BE" => "\xFE\xFF".b, "UTF-16LE" => "\xFF\xFE".b,
                  "UTF-32BE" => "\x00\x00\xFE\xFF".b, "UTF-32LE" => "\xFF\xFE\x00\x00".b }.freeze
  private def __bom_dummy(name) = name && BOM_DUMMY__[name.upcase]
  # BOM を剥がし、[具体エンコーディング名, 本体] を返す。BOM が無いのは
  # CRuby では不正バイト列。
  private def __bom_strip(bin, default, from = encoding.name)
    ["#{default[0, 6]}BE", "#{default[0, 6]}LE"].each do |k|
      b = BOM_BYTES__[k]
      return [k, bin.byteslice(b.bytesize, bin.bytesize - b.bytesize)] if bin.start_with?(b)
    end
    raise Encoding::InvalidByteSequenceError.new("#{bin[0, 2].inspect} on #{from}")
  end

  # rb_econv_open_exc's "from to to with decorators": the newline / xml options as the converter's flags
  def __encode_nf_description(from_name, to_name, opts)
    flags = begin
      Encoding::Converter.__opts(opts)[0]
    rescue ArgumentError
      0
    end
    Encoding::Converter.__description(from_name, to_name, flags)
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

  def __encode_ecopts(to, opts) = encode(to, **opts)   # rb_str_encode(str, to, ecflags, ecopts) from a C extension
  private :__encode_ecopts
  def __strftime_zone_conv(to) = encode(to, invalid: :replace, undef: :replace)   # Time#strftime: a %Z zone name into the format's encoding, "?" where nothing maps
  private :__strftime_zone_conv

  def encode(*args, **opts)
    raise ArgumentError, "wrong number of arguments (given #{args.size}, expected 0..2)" if args.size > 2
    raise TypeError, "no implicit conversion of nil into String" if !args.empty? && nil.equal?(args[0])
    unless opts.empty?                                  # rb_econv_prepare_options, before any early return
      v = opts[:invalid]
      raise ArgumentError, "unknown value for invalid character option" unless v.nil? || v == :replace
      v = opts[:undef]
      raise ArgumentError, "unknown value for undefined character option" unless v.nil? || v == :replace
    end
    # nothing to convert (CRuby copies): the string's own encoding, or no target while default_internal is
    # unset or is that encoding (Rails sets it to UTF-8; ActionView's OutputBuffer does `encode!` with no
    # argument) — no Encoding.find either side
    return dup if opts.empty? && __encode_noop?(args)   # a positional Hash is an encoding argument (TypeError), not the options
    to_name   = __enc_arg(args[0])
    from_name = __enc_arg(args[1]) || encoding.name
    bt = __bom_dummy(to_name)
    bf = __bom_dummy(from_name)
    if bt || bf
      src = self
      if bf
        bin = dup.force_encoding("ASCII-8BIT")
        if !bt && opts[:invalid] == :replace && !["#{bf[0, 6]}BE", "#{bf[0, 6]}LE"].any? { bin.start_with?(BOM_BYTES__[_1]) }
          unit = bf.start_with?("UTF-16") ? 2 : 4             # no BOM: every code unit is invalid
          rep = opts[:replace] || (to_name.to_s.upcase.start_with?("UTF-") ? "\uFFFD" : "?")
          return (rep * ((bin.bytesize + unit - 1) / unit)).encode(to_name)
        end
        from_name, body = __bom_strip(bin, bf, from_name)
        src = body.force_encoding(from_name)
      end
      return src.encode(to_name, from_name, **opts) unless bt
      out = src.encode(bt, from_name, **opts)
      return (BOM_BYTES__[bt] + out.b).force_encoding(to_name)
    end
    if to_name.nil?
      di = Encoding.default_internal
      if di.nil?   # no conversion; invalid: :replace still scrubs and xml: still escapes (CRuby)
        raise Encoding::ConverterNotFoundError, "code converter not found (#{__encode_nf_description("", "", opts)})" if !opts.empty? && __encode_nl_conflict?(opts)
        s = __encode_decorate(dup, opts).force_encoding(from_name)
        s = s.scrub(*[opts[:replace]].compact) if opts[:invalid] == :replace && !__encode_decorated?(opts)   # decorators alone leave broken bytes (CRuby)
        if (xml = opts[:xml])
          raise ArgumentError, "unexpected value for xml option: #{xml}" unless xml == :text || xml == :attr
          s = __xml_escape(s, xml)
        end
        return s
      end
      to_name = di.name
      opts = opts.merge(invalid: :replace, undef: :replace) if args.empty?   # str_transcode0's argc == 0
    end
    tenc = Encoding.__find_or_nil(to_name)
    senc = Encoding.__find_or_nil(from_name)
    same = to_name.casecmp(from_name) == 0 || (!tenc.nil? && tenc == senc)   # "sjis" is Windows-31J
    if (tenc.nil? || senc.nil?) && !same
      raise Encoding::ConverterNotFoundError, "code converter not found (#{__encode_nf_description(from_name, to_name, opts)})"
    end
    if (r = opts[:replace]) && !(r = Encoding::Converter.__strval(r)).valid_encoding?
      raise ArgumentError, "replacement string is broken: #{r.dump} as #{r.encoding}"
    end
    if !opts.empty? && __encode_nl_conflict?(opts)   # the newline decorators cannot be chained
      raise Encoding::ConverterNotFoundError, "code converter not found (#{same ? __encode_nf_description("", "", opts) : __encode_nf_description(from_name, to_name, opts)})"
    end
    xml = opts[:xml]
    # escaping around a stateful or ASCII-incompatible side needs the decorator inside the econv chain
    if xml && (__encode_econv?(from_name) || __encode_econv?(to_name) || /\A(?:ISO-?2022-JP)\z/i.match?(to_name) ||
               (senc && !senc.ascii_compatible?) || (tenc && !tenc.ascii_compatible?))
      # str_transcode0: two ASCII-incompatible sides meet in UTF-8; one encoding is decorators only
      src = dup.force_encoding(from_name)
      same_enc = from_name.casecmp?(to_name) || (senc && senc == tenc)
      src = src.scrub(*[opts[:replace]].compact) if same_enc && opts[:invalid] == :replace && !src.valid_encoding?   # the UTF-8 meeting below would stop at the broken unit
      if senc && tenc && !senc.ascii_compatible? && !tenc.ascii_compatible?
        src = src.encode(Encoding::UTF_8); from_name = "UTF-8"; senc = Encoding::UTF_8
      end
      from_name = to_name = "" if from_name.casecmp?(to_name) || (senc && senc == tenc)
      return __encode_econv(src, from_name, to_name, opts).force_encoding(tenc || to_name)
    end
    # a stateful side with fallback: too: the loop below restarts mid-string (source) / inserts without the shift back (target)
    if !same && (__encode_econv?(from_name) || __encode_econv?(to_name) || (!opts[:fallback].nil? && [from_name, to_name].any? { _1.match?(/\AISO-2022-JP|\A(?:SJIS|UTF8)-(?:DoCoMo|KDDI|SoftBank)\z/i) }))
      return __encode_econv(dup.force_encoding(from_name), from_name, to_name, opts)
    end
    if same && senc && !senc.ascii_compatible? && !xml && opts[:invalid] != :replace && __encode_decorated?(opts) &&
       !(raw = dup.force_encoding(from_name)).valid_encoding?
      raw.encode(Encoding::UTF_8)   # CRuby decorates in UTF-8 for a UTF-16 / 32 string: the broken unit raises there
    end
    src = __encode_decorate(same ? dup : dup.force_encoding(from_name), opts)

    if xml
      raise ArgumentError, "unexpected value for xml option: #{xml}" unless xml == :text || xml == :attr
      unesc = src   # CRuby escapes after decoding: a broken byte is reported against the source as given
      src = __xml_escape(src, xml)
    end

    # decorators only (an ASCII-compatible encoding on both sides): the bytes are not checked, invalid ones stay (CRuby)
    return src.force_encoding(to_name) if same && senc&.ascii_compatible? && __encode_decorated?(opts)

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
    unless __transcodable?(to_name) && __transcodable?(from_name) || (__transcodable?(to_name = tenc.name) && __transcodable?(from_name = senc.name))   # an alias (CP866)
      # 7-bit content needs no converter at all (CRuby allows it)
      return src.force_encoding(to_name) if src.ascii_only? && tenc.ascii_compatible?
      raise Encoding::ConverterNotFoundError, "code converter not found (#{__encode_nf_description(senc.name, tenc.name, opts)})"
    end

    # The replacement is inserted verbatim, so it has to be in the TARGET
    # encoding already.  CRuby's default is U+FFFD for UTF-8 / 16 / 32, "?" for any other (get_replacement_character).
    repl = opts[:replace]
    repl = repl.to_str if !repl.nil? && !repl.is_a?(String)
    if repl.nil?
      # only invalid: / undef: :replace insert it (xml: alone writes charrefs), so the common path builds none
      repl = (flags & 3) == 0 ? nil : __transcode(tenc.name.match?(/\A(?:UTF-(?:8|16|32)|CESU-8)/) ? "\uFFFD" : "?", "UTF-8", to_name, 0, "")
    elsif repl.encoding.name.casecmp(to_name) != 0
      conv = __transcode(repl, repl.encoding.name, to_name, 0, "")
      # CRuby opens no converter for 7-bit content; else a replacement it cannot convert (rb_econv_set_replacement) is a ConverterNotFoundError
      raise Encoding::ConverterNotFoundError, "code converter not found (#{__encode_nf_description(senc.name, tenc.name, {})})" unless conv.is_a?(String) || (src.ascii_only? && tenc.ascii_compatible?)
      repl = conv.is_a?(String) ? conv : +""
    end

    fb = opts[:fallback]
    fb = __encode_fallback_prep(fb) unless fb.nil?   # the common path (no fallback:) makes no call
    out = +""
    pos_src = src
    olen = bytesize
    loop do
      r = __transcode(pos_src, from_name, to_name, flags, repl)
      if r.is_a?(String)
        out = out.empty? ? r : (out + r)
        break
      end
      partial, code, idx, cp, ch = r
      out += partial
      if code == 0 || code == 3
        __econv_raise((xml ? unesc : pos_src), from_name, to_name, opts)   # after a fallback: from where the conversion stopped
        raise Encoding::InvalidByteSequenceError.new("#{ch.b.inspect} on #{senc.name}")
                .__set_info(senc.name, tenc.name, ch.b, nil, code == 3)
      end
      # CRuby hands the char of the failing leg: UTF-8 unless the source byte itself has no mapping (4) or the converter is direct (5)
      fbch = (fb.nil? || code == 4 || code == 5 || senc == Encoding::UTF_8) ? ch : (cp ? cp.chr(Encoding::UTF_8) : ch.dup.force_encoding(Encoding::UTF_8))
      rep = __encode_fallback(fb, fbch)
      raise RuntimeError, "string modified" if bytesize != olen   # transcode_loop (Bug #22330)
      if rep.nil? && code == 5                         # a direct converter (EUC-JP <-> Shift_JIS): the raw char
        raise Encoding::UndefinedConversionError.new("#{ch.b.inspect} from #{senc.name} to #{tenc.name}")
                .__set_info(senc.name, tenc.name, ch.dup.force_encoding(senc))
      end
      if rep.nil?
        __econv_raise(src, from_name, to_name, opts) if fb.nil?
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

  # stateless-ISO-2022-JP / CP5022x (rare) go through the econv: the C path maps via Unicode and loses JIS codes Unicode lacks
  def __encode_econv?(name) = name.match?(/\Astateless-ISO-2022-JP\z|\ACP5022[01]\z/i)
  private :__encode_econv?

  # transcode_loop on an Encoding::Converter: decorators by flag, fallback: through insert_output
  def __encode_econv(src, from_name, to_name, opts)
    flags, repl = Encoding::Converter.__opts(opts)
    from_name = Encoding.__find_or_nil(from_name)&.name || from_name unless from_name.empty?   # "sjis" is Windows-31J
    to_name = Encoding.__find_or_nil(to_name)&.name || to_name unless to_name.empty?
    ec = Encoding::Converter.allocate
    if Encoding::Converter.__open(from_name, to_name, flags, ec).nil? || (repl && !ec.__set_replacement(repl.b, repl.encoding.name))
      raise Encoding::Converter.__not_found(from_name, to_name, flags)
    end
    fb = opts[:fallback]
    fb = __encode_fallback_prep(fb) unless fb.nil?   # the common path (no fallback:) makes no call
    out = "".b
    inp = [src.b, 0, src.bytesize]
    while true
      res = ec.__convert(inp, [out, nil], 0)
      if res == :undefined_conversion && !fb.nil?
        _, _, bytes, _ = ec.instance_variable_get(:@le)
        se = Encoding.__find_or_nil(ec.instance_variable_get(:@le)[0])
        rep = __encode_fallback(fb, se ? bytes.dup.force_encoding(se) : bytes.dup)
        if rep
          raise ArgumentError, "too big fallback string" unless ec.__insert_output(rep.b, rep.encoding.name)
          next
        end
      end
      raise ec.__exception unless res == :finished
      break
    end
    to_name.empty? ? out : out.force_encoding(to_name)
  end
  private :__encode_econv

  # CRuby builds String#encode's exception in the econv: on the error path, rerun the conversion there
  def __econv_raise(src, from_name, to_name, opts)
    flags = opts[:invalid] == :replace ? Encoding::Converter::INVALID_REPLACE : 0
    flags |= Encoding::Converter::UNDEF_REPLACE if opts[:undef] == :replace
    ec = Encoding::Converter.allocate
    from_name = Encoding.__find_or_nil(from_name)&.name || from_name   # the table has no aliases
    to_name = Encoding.__find_or_nil(to_name)&.name || to_name
    return if Encoding::Converter.__open(from_name, to_name, flags, ec).nil?
    res = ec.__convert([src.b, 0, src.bytesize], ["".b, nil], 0)
    e = res == :finished ? nil : ec.__exception
    raise e if e
  end
  private :__econv_raise

  # newline decorators, applied before the conversion (all ASCII edits)
  def __encode_decorate(r, opts)
    nl = opts[:newline]
    if nl
      raise ArgumentError, nl.is_a?(Symbol) ? "unexpected value for newline option: #{nl}" : "unexpected value for newline option" unless %i[universal crlf cr lf].include?(nl)
      opts = { "#{nl}_newline".to_sym => true }
    end
    return __encode_decorate_broken(r, opts) unless r.valid_encoding?   # a regexp / gsub raises on a broken string
    unless r.encoding.ascii_compatible? || r.encoding.dummy?   # UTF-16 / 32: CR and LF in its own encoding
      cr, lf = "\r".encode(r.encoding), "\n".encode(r.encoding)
      return r.gsub(cr + lf, lf).gsub(cr, lf) if opts[:universal_newline] || opts[:lf_newline]
      return r.gsub(lf, cr) if opts[:cr_newline]
      return r.gsub(lf, cr + lf) if opts[:crlf_newline]
      return r
    end
    if opts[:universal_newline] || opts[:lf_newline] then r.gsub(/\r\n|\r/, "\n")
    elsif opts[:cr_newline]     then r.gsub("\n", "\r")
    elsif opts[:crlf_newline]   then r.gsub("\n", "\r\n")
    else r
    end
  end
  private :__encode_decorate

  # rb_econv_open: at most one newline decorator (newline: replaces the *_newline flags)
  def __encode_nl_conflict?(opts)
    return false unless opts[:newline].nil?
    n = 0
    n += 1 if opts[:universal_newline]
    n += 1 if opts[:crlf_newline]
    n += 1 if opts[:cr_newline]
    n += 1 if opts[:lf_newline]
    n > 1
  end
  private :__encode_nl_conflict?

  def __encode_decorated?(opts) = !!(opts[:xml] || opts[:newline] || opts[:universal_newline] || opts[:crlf_newline] || opts[:cr_newline] || opts[:lf_newline])
  private :__encode_decorated?

  # xml: :text / :attr escapes; on the bytes when the string is broken (a regexp / gsub raises there)
  def __xml_escape(src, xml)
    enc = src.encoding
    r = src.valid_encoding? ? src : src.b
    r = r.gsub("&", "&amp;").gsub("<", "&lt;").gsub(">", "&gt;")
    r = %Q{"#{r.gsub('"', "&quot;").gsub("'", "&apos;")}"} if xml == :attr
    r.force_encoding(enc)
  end
  private :__xml_escape

  # the same edits on the bytes of a string with an invalid sequence (the invalid part is dealt with by the conversion after)
  def __encode_decorate_broken(r, opts)
    enc = r.encoding
    b = r.b
    univ = opts[:universal_newline] || opts[:lf_newline]
    return r unless univ || opts[:cr_newline] || opts[:crlf_newline]
    if enc.ascii_compatible? || enc.dummy?
      b = b.gsub(/\r\n|\r/n, "\n") if univ
      b = b.gsub("\n", "\r") if opts[:cr_newline]
      b = b.gsub("\n", "\r\n") if opts[:crlf_newline]
      return b.force_encoding(enc)
    end
    w = enc.name.start_with?("UTF-32") ? 4 : 2           # the other non-ASCII-compatible encodings are fixed-width UTF-16 / 32
    cr, lf = "\r".encode(enc).b, "\n".encode(enc).b
    units = b.scan(/.{#{w}}/mn)
    tail = b.byteslice(units.size * w..) || "".b
    out = "".b
    i = 0
    while i < units.size
      u = units[i]
      if univ && u == cr
        i += 1 if units[i + 1] == lf
        out << lf
      elsif opts[:cr_newline] && u == lf then out << cr
      elsif opts[:crlf_newline] && u == lf then out << cr << lf
      else out << u
      end
      i += 1
    end
    (out << tail).force_encoding(enc)
  end
  private :__encode_decorate_broken

  # rb_econv_prepare_options: a Hash (to_hash), Proc, Method or anything with a public #[]; else no fallback at all
  def __encode_fallback_prep(v)
    return nil if v.nil?
    h = Hash.try_convert(v)
    return h unless h.nil?
    return v if (v.is_a?(Proc) || v.is_a?(Method) || v.is_a?(UnboundMethod) || v.respond_to?(:[]))
    nil
  end
  private :__encode_fallback_prep

  # transcode_loop's fallback_func; nil is "no replacement" and the caller raises UndefinedConversionError
  def __encode_fallback(fb, ch)
    return nil if fb.nil?
    v = if fb.is_a?(Hash) then fb[ch]
        elsif (fb.is_a?(Proc) || fb.is_a?(Method)) then fb.call(ch)
        elsif fb.is_a?(UnboundMethod) then raise(TypeError, "can't call unbound method; bind first")
        else fb.public_send(:[], ch)
        end
    return nil if v.nil?
    return v if v.is_a?(String)
    raise TypeError, "no implicit conversion of #{Kernel.__cname(v)} into String" unless v.respond_to?(:to_str, true)
    s = v.to_str
    raise TypeError, "can't convert #{Kernel.__cname(v)} into String (#{Kernel.__cname(v)}#to_str gives #{Kernel.__cname(s)})" unless s.is_a?(String)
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
  private_constant :ENC_BY_TAG__, :BOM_DUMMY__, :BOM_BYTES__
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
      # fixed (asked for, or by a \xNN above 0x7f, \p, a raw high byte: korb_re_n_pins) is binary; else plain 7-bit
      return (o & 16) != 0 ? Encoding::ASCII_8BIT : Encoding::US_ASCII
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
    if empty? && (m.start_with?("tr") || m.start_with?("delete"))   # CRuby returns before reading the sets
      return m.end_with?("!") ? nil : String.new(self)
    end
    tr = m.start_with?("tr")
    cur = self                                         # the string whose encoding the result takes
    e1 = nil                                           # that of the receiver and the first set
    args.each do |a|
      unless Encoding.compatible?(cur, a)
        n1, n2 = [cur.encoding, a.encoding].map { |x| x == Encoding::BINARY ? "BINARY (ASCII-8BIT)" : x.name }
        raise Encoding::CompatibilityError, "incompatible character encodings: #{n1} and #{n2}"
      end
      cur = a if tr && !a.ascii_only? && cur.ascii_only?   # "a".b.tr("a", euc) is EUC-JP; delete checks each set with self only
      e1 ||= cur.encoding
    end
    e = tr && !args[1].empty? ? cur.encoding : encoding  # delete (tr with "" too) / squeeze keep the receiver's
    fz = m.end_with?("!") && frozen?                    # reported after the sets' own errors
    unless valid_encoding?
      "a".dup.force_encoding(encoding).__send__(m.to_s.chomp("!"), *args) if encoding.ascii_compatible?   # the sets' errors first
      replace(self) if fz
      raise ArgumentError, "invalid byte sequence in #{encoding}"
    end
    all = m.start_with?("tr_s") && e != encoding && e != e1   # CRuby's tr_s takes the new encoding (tr_s!: self) with no hit too
    if tr && args[0].empty? && !all                      # nothing to translate
      replace(self) if fz
      return m.end_with?("!") ? nil : String.new(self)
    end
    args.each { |a| raise ArgumentError, "invalid byte sequence in #{a.encoding}" unless a.valid_encoding? }
    if tr && !cur.equal?(self) && ascii_only? && cur.encoding.name.match?(/\AUTF-8\z|\AUS-ASCII\z/)
      u = dup.force_encoding(cur.encoding)               # an ASCII receiver taking a UTF-8 argument's encoding
      return __korb_wide_tr_hit(m, u, args, fz, all) { |x| x.force_encoding(e) }
    end
    if !tr && encoding.ascii_compatible? && ascii_only? &&
       args.all? { |a| a.ascii_only? || a.encoding == Encoding::UTF_8 || a.encoding == Encoding::BINARY }
      u = dup.force_encoding(Encoding::BINARY)           # no set can hold more than its ASCII characters
      r = u.__send__(m, *args)
      replace(self) if fz
      return r unless r.is_a?(String)
      return r.equal?(u) ? replace(u.force_encoding(e)) : r.force_encoding(e)
    end
    # EUC-JP / Shift_JIS …: each character becomes a stand-in code point in the same order as its own
    # (CRuby compares tr ranges by the encoding's code), so the UTF-8 path does the work; nothing unmapped is lost
    if e.ascii_compatible? && (st = __korb_mb_standin(self)) && (sargs = args.each_with_index.map { |a, i| __korb_mb_standin(a, true, !(tr && i == 1)) }).all?
      u, args = st, sargs
      back = ->(x) { __korb_mb_from_standin(x, e) }
    else
      args = args.map { |a| a.encode(Encoding::UTF_8) }
      u = encode(Encoding::UTF_8)
      back = ->(x) { x.encode(e) }
    end
    return __korb_wide_tr_hit(m, u, args, fz, all, &back) if tr
    r = u.__send__(m, *args)
    if m.end_with?("!")
      replace(self) if fz
      return nil if r.nil?
      replace(back.(u))
      return self
    end
    r.is_a?(String) ? back.(r) : r
  end
  private :__korb_wide_tr
  # tr / tr_s of the working copy `u`; when no character was in the set the receiver keeps its encoding too
  private def __korb_wide_tr_hit(m, u, args, fz, all)
    bang = m.end_with?("!")
    hit = u.__send__(bang ? m : :"#{m}!", *args) || all
    replace(self) if fz
    return bang ? nil : String.new(self) unless hit
    r = yield(u)
    bang ? replace(r) : String.new(r)
  end
  # code ≤ 0xFF as is, two bytes at +0x10000, EUC's 0x8F three bytes from 0x20000 (nil: a longer character)
  private def __korb_mb_map(cp)
    if cp < 0x100 then cp
    elsif cp < 0x10000 then cp + 0x10000
    elsif (cp >> 16) == 0x8F && cp <= 0x8FFFFF then cp - 0x8F0000 + 0x20000
    end
  end
  # a tr set's "x-y" between multibyte characters takes only the codes that are characters (Shift_JIS has no 0x837F)
  private def __korb_mb_standin(str, set = false, neg = false)
    e = str.encoding
    chars = str.each_char.to_a
    cps = []
    i = 0
    if neg && chars.size > 1 && chars[0] == "^"
      cps << 0x5E
      i = 1
    end
    while i < chars.size
      ch = chars[i]
      cp = (ch.valid_encoding? ? __korb_mb_map(ch.ord) : ch.getbyte(0)) or return nil
      if set && ch == "\\" && i + 1 < chars.size
        c2 = __korb_mb_map(chars[i + 1].valid_encoding? ? chars[i + 1].ord : chars[i + 1].getbyte(0)) or return nil
        cps << cp << c2; i += 2; next
      end
      if set && chars[i + 1] == "-" && i + 2 < chars.size && (h = chars[i + 2]) &&
         ((ch.ascii_only? && h.ascii_only?) || (ch.valid_encoding? && h.valid_encoding? && ch.ord > h.ord))
        cps << cp << 0x2D << (__korb_mb_map(h.ord) or return nil)   # a range of ASCII, or a descending one, stays as written
        i += 3
        next
      end
      if set && chars[i + 1] == "-" && i + 2 < chars.size && !(ch.ascii_only? && chars[i + 2].ascii_only?) &&
         ch.valid_encoding? && chars[i + 2].valid_encoding? && (lo = ch.ord) <= (hi = chars[i + 2].ord)
        (lo..hi).each do |code|
          k = code > 0xFFFF ? 3 : code > 0xFF ? 2 : 1
          b = "".b
          (k - 1).downto(0) { |sh| b << ((code >> (8 * sh)) & 0xFF) }
          b.force_encoding(e)
          next unless b.valid_encoding? && b.length == 1
          m = __korb_mb_map(code) or return nil
          cps << 0x5C if code == 0x5C || code == 0x2D || code == 0x5E   # spelled out: a literal \ - ^
          cps << m
        end
        i += 3
        next
      end
      cps << cp
      i += 1
    end
    cps.pack("U*")
  end
  private def __korb_mb_from_standin(u, e)
    out = "".b
    u.each_codepoint do |cp|
      if cp < 0x100 then out << cp
      elsif cp < 0x20000 then cp -= 0x10000; out << (cp >> 8) << (cp & 0xFF)
      else cp -= 0x20000; out << 0x8F << (cp >> 8) << (cp & 0xFF)
      end
    end
    out.force_encoding(e)
  end
end

class String
  # The backward searches (rindex / byterindex / rpartition) with a \G pattern: \G is where the search starts, the
  # byte offset `stopb`.  Returns `re` with every \G replaced by an assertion that holds only there.
  private def __back_g(re, stopb)
    src = re.source
    enc = src.encoding
    src = src.encode(Encoding::UTF_8) unless enc.ascii_compatible?
    rest = byteslice(stopb..)
    at = if stopb == 0 then "\\A"
         elsif rest.empty? then "\\z"
         elsif encoding.ascii_compatible? && (re.options & Regexp::NOENCODING) == 0   # the text itself fails early
           "(?=(?-imx:#{Regexp.escape(rest)})\\z)"
         else
           # /n reads any subject byte by byte; 100000 is the longest repeat there is
           q, r = ((re.options & Regexp::NOENCODING) != 0 ? rest.bytesize : rest.length).divmod(100_000)
           "(?=(?m:#{"(?:.{100000}){#{q}}" if q > 0}.{#{r}})\\z)"
         end
    depth = 0                                       # of character classes, where \G is a plain G
    ext = (re.options & Regexp::EXTENDED) != 0
    out = src[0, 0].dup
    pos = 0
    while (m = src.match(((ext && depth == 0) ? /\\.|\(\?#(?:\\.|[^)\\])*\)|\[\^?\]?|\]|#[^\n]*/m : /\\.|\(\?#(?:\\.|[^)\\])*\)|\[\^?\]?|\]/m), pos))
      t = m[0]
      out << src[pos...m.begin(0)] << ((t == "\\G" && depth == 0) ? at : t)
      if t.start_with?("[") then depth += 1
      elsif t == "]" && depth > 0 then depth -= 1
      end
      pos = m.end(0)
    end
    out << src[pos..]
    out = out.encode(enc) unless enc.ascii_compatible?
    verbose, $VERBOSE = $VERBOSE, nil               # the pattern has warned already
    begin
      re.timeout ? Regexp.new(out, re.options, timeout: re.timeout) : Regexp.new(out, re.options)
    ensure
      $VERBOSE = verbose
    end
  end
end

# CRuby defines the module at boot (string.c); lib/unicode_normalize/normalize.rb fills it on the first use
module UnicodeNormalize; end

# CRuby undefines Encoding's allocator: an Encoding cannot be copied (Kernel#dup / clone raise: alloc_plain == 3 in C)
class Encoding
  # Marshal writes only the name, and loading finds the one Encoding (CRuby's enc_dump / enc_load)
  def _dump(_limit = nil) = name.encode(Encoding::US_ASCII)
  def self._load(str) = Encoding.find(str)
end
