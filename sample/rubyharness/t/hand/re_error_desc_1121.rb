# RegexpError quotes the pattern as #inspect does: `/` escaped, control and invalid bytes as \xHH (CRuby rb_reg_desc)
def t(s) = (Regexp.new(s) rescue p $!.message)
t("\\c\xFF".b); t("(\xFF".b); t("(\xE3\x81\x82".force_encoding("UTF-8")); t("(\xE3\x81".force_encoding("UTF-8"))
t("(\t\e"); t("[\x01-"); t("(\u3042"); t("(/"); t("(\xE3\x81\x82\xFF".b)
p((eval('/(\//') rescue $!.class))
p(/a\/b/.inspect, /\x01/.inspect, Regexp.new("\xFF".b).inspect)
t("a{3,1}"); p((Regexp.new("a{5,4}") rescue $!.class)), Regexp.new("{2,1}").source
