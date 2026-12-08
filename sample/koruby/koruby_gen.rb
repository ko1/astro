# koruby v2 — ASTroGen extension (slots ABI; docs/v2_design.md §7).
#
# The v2 @eval contract has TWO forms, selected by the declared type
# (v2_design §7.2):
#
#   korb_value x@eval      — no staging: the glue passes the child's result in a
#                        register.  Allowed ONLY for the LAST @eval operand
#                        (no later sibling evaluation can GC it away) and only
#                        when the body consumes it before its first GC point.
#   korb_ref x@eval  — the glue stores the result below the cursor
#                        (staging = rooting) and passes a korb_ref to the
#                        slot.  Survives sibling-eval GCs; fixup-safe reads
#                        via KORB_REF_GET.
#
# slot_count counts only korb_ref children + $tmp slots; register children
# occupy no slot.  Cursor identifier is `slots` (not the framework default
# `sp`) — set via the base `cursor_name` hook.

require 'astrogen'
ASTroGen.value_type = 'korb_value'

class KorubyNodeDef < ASTroGen::NodeDef
  # the statement-chain annotation (`korb_value x@eval_seq`); the one place its name is spelled
  EVAL_SEQ_ANN = 'eval_seq'
  # EXPERIMENT KORB_TYHINT: Hopt = structural hash + the storageless type hints (node_hopt.c, .hopt_func);
  # the code store's PGC mode names SDs by it (PGSD_<Hopt>) and finds them again through hopt_index.txt.
  register_gen_task :hopt,
    func_typedef: "typedef node_hash_t (*node_hash_func_t)(struct Node *n);",
    func_prefix: "HOPT_",
    kind_field: "node_hash_func_t hopt_func"

  # WALK_<name> visits the NODE operands (pre-order through korb_node_walk: TracePoint's dispatcher swap)
  register_gen_task :walk,
    func_typedef: "typedef bool (*node_walk_fn_t)(struct Node *n, void *a); typedef void (*node_walk_func_t)(struct Node *n, node_walk_fn_t fn, void *a);",
    func_prefix: "WALK_",
    kind_field: "node_walk_func_t walk_func"

  # EXPERIMENT KORB_BONSAI: LABEL_<name> prints the node's own readable operands (symbols, embedded values, strings)
  register_gen_task :label,
    func_typedef: "struct korb_vm; typedef void (*node_label_func_t)(FILE *fp, struct Node *n, const struct korb_vm *vm);",
    func_prefix: "LABEL_",
    kind_field: "node_label_func_t label_func"

  # PROF_<name>: the profile walk of one node (docs/profile_spec.md §7: the names for Hn, the shape, the children in order)
  register_gen_task :prof,
    func_typedef: "struct korb_prof_walk; typedef void (*node_prof_func_t)(struct Node *n, struct korb_prof_walk *w);",
    func_prefix: "PROF_",
    kind_field: "node_prof_func_t prof_func"

  def build_prof
    <<~C__
    // This file is auto-generated from #{@file}.
    // profile walk (docs/profile_spec.md)

    #{@nodes.map{|name, n| n.build_prof_func}.join("\n")}
    C__
  end

  def build_label
    <<~C__
    // This file is auto-generated from #{@file}.
    // node operand labels for the bonsai dump — EXPERIMENT KORB_BONSAI
    void korb_label_sym(FILE *fp, const struct korb_vm *vm, korb_id id);
    void korb_label_syms(FILE *fp, const struct korb_vm *vm, const uint32_t *ids, uint32_t cnt);
    void korb_label_value(FILE *fp, const struct korb_vm *vm, korb_value v);
    void korb_label_cstr(FILE *fp, const char *s);
    void korb_label_double(FILE *fp, double d);

    #{@nodes.map{|name, n| n.build_label_func}.join("\n")}
    C__
  end

  def build_walk
    <<~C__
    // This file is auto-generated from #{@file}.
    // NODE operand walkers (korb_node_walk)

    #{@nodes.map{|name, n| n.build_walk_func}.join("\n")}
    C__
  end

  def build_hopt
    <<~C__
    // This file is auto-generated from #{@file}.
    // Hopt (structural + type hint) hash functions — EXPERIMENT KORB_TYHINT

    #{@nodes.map{|name, n| n.build_hopt_func}.join("\n")}
    C__
  end

  # the header up to its last `)` (the base's greedy `(.+)\(` would split at a paren inside the operands)
  def parse_def_head(lines, option)
    head = lines.shift
    raise "illformed node header: #{head}" unless /^([^(]+)\((.+)\)$/ =~ head
    self.class::Node.new($1, $2, option)
  end

  class Node < ASTroGen::NodeDef::Node
    def result_type = "RESULT"

    # `NODE_DEF @kind_profile(ty[, type])` (docs/profile_spec.md §3.2): the slot is a storageless operand added last
    # (korb_tyhint_t = operand kinds; korb_sitehint_t = a send site's cache category, PGSITE)
    def initialize(name, fields_str, option)
      kinds = option.to_s.scan(/@kind_profile\((\w+)(?:,\s*(\w+))?\)/)
      fields_str = [fields_str, *kinds.map { |nm, ty| "#{ty || 'korb_tyhint_t'} #{nm}" }].join(', ')
      super(name, fields_str, option&.gsub(/@kind_profile\([^)]*\)/, '')&.strip)
      # the type decides how an operand is treated; an old untyped spelling would silently become a structural constant
      @operands.each do |op|
        raise "#{name}.#{op.name}: #{op.type} — use korb_line / korb_flink (the type decides, not the name)" if %w[line flink].include?(op.name) && !op.typed
      end
    end

    # EXPERIMENT KORB_BONSAI: a trace build (KORB_BONSAI_TRACE=1, the wasm viewer) samples every Nth dispatch
    def dispatch_prologue = "#if KORB_BONSAI_TRACE\n    c->vm->bonsai_last = n;\n    if (UNLIKELY(--c->vm->bonsai_left == 0)) korb_bonsai_sample(c, n);\n#endif\n"

    def build_label_func
      lines = @operands.filter_map do |op|
        next if op.storageless? || op.ref? || op.node? || op.children?
        fld = "n->u.#{@name}.#{op.name}"
        if op.typed
          (l = op.typed_c(:label, fld, @name)) && "    #{l}"
        elsif op.storage_type == 'korb_value'
          "    korb_label_value(fp, vm, #{fld});"
        elsif op.storage_type == 'double'
          "    korb_label_double(fp, #{fld});"
        elsif op.storage_type =~ /\Aconst char \*\z/
          "    korb_label_cstr(fp, #{fld});"
        end
      end
      <<~C
      static void
      LABEL_#{name}(FILE *fp, NODE *n, const struct korb_vm *vm)
      {
          (void)fp; (void)n; (void)vm;
      #{lines.join("\n")}
      }
      C
    end

    # the typed operands' names go into Hn (OPERAND_TYPES prof)
    def build_prof_func
      lines = @operands.filter_map do |op|
        # @kind_profile (docs/profile_spec.md §3.2): a korb_tyhint_t operand is this node's kind slot
        next "    korb_prof_kind(w, n);" if op.type == 'korb_tyhint_t'
        next "    korb_prof_site(w, n);" if op.type == 'korb_sitehint_t'
        next if op.storageless?
        fld = "n->u.#{@name}.#{op.name}"
        if op.children?
          "    for (uint32_t _i = 0; _i < #{fld}_cnt; _i++) korb_prof_child(w, #{fld}[_i]);"
        elsif op.node? && op.count_profile?
          "    korb_prof_count_child(w, #{fld});"
        elsif op.node?
          "    korb_prof_child(w, #{fld});"
        elsif op.typed
          (pr = op.typed_c(:hn, fld, @name)) && "    #{pr}"
        end
      end
      <<~C
      static void
      PROF_#{name}(NODE *n, struct korb_prof_walk *w)
      {
          (void)n; (void)w;
      #{lines.join("\n")}
      }
      C
    end

    def build_walk_func
      lines = @operands.filter_map do |op|
        fld = "n->u.#{@name}.#{op.name}"
        if op.children?
          "    for (uint32_t _i = 0; _i < #{fld}_cnt; _i++) korb_node_walk(#{fld}[_i], fn, a);"
        elsif op.node?
          "    korb_node_walk(#{fld}, fn, a);"
        end
      end
      <<~C
      static void
      WALK_#{name}(NODE *n, node_walk_fn_t fn, void *a)
      {
          (void)n; (void)fn; (void)a;
      #{lines.join("\n")}
      }
      C
    end

    # Pool mode (docs/idea_code_store.md §2.4): site-specific operands come from
    # the SD instance's hole table.  `KORUBY_POOL=0` at codegen restores the
    # runtime NODE references (A/B only).
    def self.pool_mode? = ENV['KORUBY_POOL'] != '0'

    # Dispatcher signature: (CTX *c, NODE *n, korb_value *slots)
    def common_param_count = 3

    def cursor_name = "slots"

    def child_dispatch_args(slot, field)
      "c, #{field}, slots"
    end

    # Claim our slot area on entry (child-self-advance): `slots` from the
    # parent is the parent's top; advance by slot_count so our staged
    # children / $tmps live at negative offsets below our own cursor.
    def slot_area_prologue
      slot_count > 0 ? "slots += #{slot_count};" : ""
    end

    def ref_children = @operands.select { |op| op.child? && op.type == 'korb_ref' }
    def reg_children = @operands.select { |op| op.child? && op.type == 'korb_value' }

    # slot_count = staged (korb_ref) children + $tmp slots.  Register
    # children are excluded — they never touch the slot area.
    def children_op = @operands.find(&:children?)

    # @framehdr: the node reserves the callee's header cells (and so stores the
    # frame link itself, from a hole its cursor advance allocates).
    def framehdr? = @option.include?('@framehdr')
    # the operand a @framehdr node stores into the callee's link cell (OPERAND_TYPES frame_link)
    def frame_link_op = @operands.find { |op| op.typed&.frame_link }

    # Operands whose type reads them lazily (OPERAND_TYPES lazy): EVAL_<node>_H takes a hole ref (node.h KORB_FLINK_GET).
    def lazy_ops = @operands.select { |op| op.typed && op.sd_binding == :lazy }
    def lazy_flink? = !lazy_ops.empty?
    def sd_eval_name = lazy_flink? ? "EVAL_#{@name}_H" : "EVAL_#{@name}"

    # The _H twin of EVAL_<node>: the same body with each lazy operand read at each use; SD translation units only.
    def build_eval_body
      s = seq_op ? without_seq_links { super } : super
      return s unless lazy_flink?
      h = s.sub("EVAL_#{@name}(", "EVAL_#{@name}_H(")
      lazy_ops.each do |op|
        lz = op.typed.lazy
        h = h.sub(/\b#{Regexp.escape(op.type)} #{op.name}\b/, "#{lz[:ref]} #{op.name}").sub("\n{\n", "\n{\n#define #{op.name} #{lz[:get]}(#{op.name})\n")
        raise "lazy #{op.name}: #{@name}" unless h.include?("#{lz[:ref]} #{op.name}") && h.include?("#define #{op.name}")
      end
      undefs = lazy_ops.map { |op| "#undef #{op.name}" }.join("\n")
      "#{s}\n#if defined(ASTRO_SD_PATCH) || defined(ASTRO_SD_POOL)\n#{h}\n#{undefs}\n#endif"
    end

    # Same as the base, but the operand-name suffix set also accepts @eval_all
    # (placed before @eval so it wins the alternation on "@eval_all").
    def parse_operands(str)
      suffix_re = /(?:@ref|@eval_all|@#{EVAL_SEQ_ANN}|@eval)?(?:@count_profile)?/
      owner = self
      @operands = str.split(',').tap do
        @prefix_args = it.shift(common_param_count)
      end.map do
        raise "removed annotation (use @eval / @eval_all): #{it.strip}" if it =~ /@child(?:ren)?\b/
        raise "removed annotation (the type decides: korb_id / korb_id_list / korb_lit): #{it.strip}" if it =~ /@sym\b|@serialize\(/
        case it.strip
        when /(.+)\s+([a-zA-Z_][a-zA-Z0-9_]*#{suffix_re.source})$/
          op = self.class::Operand.new $1, $2
        when /(.+\*)([a-zA-Z_][a-zA-Z0-9_]*#{suffix_re.source})$/
          op = self.class::Operand.new $1, $2
        else
          raise "ill-formed field: #{it}"
        end
        op.owner = owner
        op
      end
      # @eval_seq: the node is one link of a statement chain, stored as two lazy children (head, tail = the next link or the last statement);
      # `@eval_seq@count_profile` counts the tail's dispatches (each link's, as master's `NODE *b@count_profile`)
      if (i = @operands.index(&:eval_seq?))
        links = %w[head tail].map { |nm| Operand.new('NODE *', nm).tap { it.owner = owner; it.seq_link = true } }
        links[1].count_profile = @operands[i].count_profile?
        @operands[i, 0] = links
      end
      @operands
    end

    def seq_op = @operands.find(&:eval_seq?)

    # the links are storage only; the body sees the last statement's value
    def without_seq_links
      all = @operands
      @operands = all.reject(&:seq_link?)
      yield
    ensure
      @operands = all
    end

    # the body must only pass the value on: interp jumps down the chain and never runs it per link
    def check_eval_seq_body
      body = @body.gsub(%r{//[^\n]*}, '').gsub(/\(void\)\s*\w+\s*;/, '').gsub(/\s+/, '')
      ok = "RESULT_OK(#{seq_op.name})"
      raise "#{@name}: an @#{EVAL_SEQ_ANN} body must be `return RESULT_OK(#{seq_op.name});`" unless ["return#{ok};", "return(#{ok});"].include?(body)
    end

    # interp walks the chain in one frame: the first link unrolled, then a loop; the last statement is a jmp to its dispatcher
    # (the body only passes the value on).  A tail stays in the loop only while its dispatcher is this one, so a counting
    # (profile), trace or SD dispatcher on a link still runs, as with master's jmp per link.
    def build_eval_seq_dispatch
      check_eval_seq_body
      d = "DISPATCH_#{@name}"
      <<~C
      static #{result_type} #{d}(#{@prefix_args.join(', ')});
      static __attribute__((no_stack_protector)) __attribute__((optimize("no-tree-sra"))) #{result_type}
      #{d}(#{@prefix_args.join(', ')})
      {
      #{dispatch_prologue}    const NODE *s = n;
          { NODE *const _hd = s->u.#{@name}.head; CHECK((*_hd->head.dispatcher)(c, _hd, slots)); s = s->u.#{@name}.tail; }
          if (s->head.dispatcher != #{d}) return (*s->head.dispatcher)(c, (NODE *)s, slots);
          do {
              NODE *const _hd = s->u.#{@name}.head;
              CHECK((*_hd->head.dispatcher)(c, _hd, slots));
              s = s->u.#{@name}.tail;
          } while (s->head.dispatcher == #{d});
          return (*s->head.dispatcher)(c, (NODE *)s, slots);
      }
      C
    end

    # SD: follow the chain while the tail is another link (the node budget counts each link, as the chain's own SDs did)
    # and lay the statements out flat in one SD; past the budget the rest stays with its dispatcher.
    # KORUBY_POOL=0 (A/B only) reads the nodes at run time through a cursor `_q` walking the links.
    def build_eval_seq_specializer
      check_eval_seq_body
      pool = pool_mode?
      hd = "u.#{@name}.head"; tl = "u.#{@name}.tail"
      stmt = lambda do |pre, field, path|
        next <<~C.chomp unless pool
                if (#{field}->head.flags.no_inline) fprintf(fp, "    #{pre}_q->#{path}->head.dispatcher(c, _q->#{path}, slots));\\n");
                else fprintf(fp, "    #{pre}%s(c, _q->#{path}, slots));\\n", #{field}->head.dispatcher_name);
        C
        <<~C.chomp
                if (#{field}->head.flags.no_inline) {
                    const uint32_t _k = astro_hole_alloc(_hf, &_h, ASTRO_HOLE_EMIT, "#{path}", -1);
                    fprintf(fp, "    NODE *const _cn%u = (NODE *)HOLE_PTR(%u);\\n    #{pre}(*_cn%u->head.dispatcher)(c, _cn%u, slots));\\n", _k, _k, _k, _k);
                } else {
                    const uint32_t _k = astro_hole_alloc(_hf, &_h, ASTRO_HOLE_EMIT, "#{path}", -1);
                    const uint32_t _o = astro_hole_sub(_hf, &_h, "#{path}", -1, #{field});
                    fprintf(fp, "    #{pre}%s(c, (NODE *)HOLE_PTR(%u), slots, P + %u));\\n", #{field}->head.dispatcher_name, _k, _o);
                }
        C
      end
      decl = lambda do |field|
        "        if (!#{field}->head.flags.no_inline) fprintf(fp, \"static inline #{result_type} %s(#{sd_inline_decl_params});\\n\", #{field}->head.dispatcher_name);"
      end
      <<~C
      static void
      SPECIALIZE_#{@name}(FILE *fp, NODE *n, bool is_public)
      {
          uint32_t _links = 0;
          NODE *_s = n;
          for (;;) {
              SPECIALIZE(fp, _s->#{hd});
              NODE *const _t = _s->#{tl};
              if (_t->head.kind != n->head.kind || ASTRO_SPEC_INDIRECT(_t)) { SPECIALIZE(fp, _t); break; }
              astro_spec_budget--;
              _s = _t;
              _links++;
          }
          const char *dispatcher_name = alloc_dispatcher_name(n);
          n->head.dispatcher_name = dispatcher_name;
      #{sd_pool_open}
          if (astro_emit_sd_comments_p()) {
              fprintf(fp, "// ");
              DUMP(fp, n, true);
              fprintf(fp, "\\n");
          }
          _s = n;
          for (uint32_t _i = 0;; _i++) {
      #{decl.("_s->#{hd}")}
              if (_i == _links) break;
              _s = _s->#{tl};
          }
      #{decl.("_s->#{tl}")}
          if (!is_public) fprintf(fp, "static inline ASTRO_SD_INLINE_ATTR ");
          fprintf(fp, "__attribute__((no_stack_protector)) #{result_type}\\n");
      #{sd_signature_emitter}
          fprintf(fp, "{\\n");
      #{sd_pool_prologue_emitter}
      #{pool ? '' : '    fprintf(fp, "    const NODE *_q = n;\\n");'}
          _s = n;
          for (uint32_t _i = 0;; _i++) {
      #{stmt.("CHECK(", "_s->#{hd}", hd)}
              if (_i == _links) break;
      #{pool ? <<~P.chomp : '        fprintf(fp, "    _q = _q->' + tl + ';\\n");'}
                struct astro_hole_op *const _dn = astro_hole_put(_hf);
                _dn->op = ASTRO_HOLE_DOWN; _dn->path = "#{tl}"; _dn->idx = -1;
      P
              _s = _s->#{tl};
          }
      #{stmt.("korb_value _c_#{seq_op.name} = UNWRAP(", "_s->#{tl}", tl)}
      #{pool ? <<~P.chomp : ''}
          for (uint32_t _i = 0; _i < _links; _i++) astro_hole_put(_hf)->op = ASTRO_HOLE_UP;
          _hf->depth += _links;   // the walker's stack also holds the links walked down
      P
          fprintf(fp, "    return EVAL_#{@name}(#{prefix_call_args.join(', ')}, _c_#{seq_op.name});\\n}\\n\\n");
      #{sd_pool_close}}
      C
    end

    def compute_slot_count
      if children_op
        raise "#{@name}: @eval_all must be the only staged operand" unless @operands.none?(&:child?)
        has_tmp = false
        scan_body(@body || "") { |m| has_tmp ||= m.start_with?('$') }
        raise "#{@name}: @eval_all node may not use $tmp slots" if has_tmp
        return 0   # the staged count is dynamic; the prologue advances by it
      end
      validate_children!
      tmp_names = []
      child_names = @operands.select(&:child?).map(&:name)
      scan_body(@body || "") do |match|
        next unless match.start_with?('$')
        name = match[1..]
        if child_names.include?(name)
          raise "#{@name}: $#{name} — @eval operands are accessed via their parameter, not $slots"
        end
        tmp_names << name unless tmp_names.include?(name)
      end
      ref_children.size + tmp_names.size
    end

    # A register (korb_value) child must be the last @eval: any later sibling
    # evaluation could GC while the value sits unrooted in a register.
    def validate_children!
      children = @operands.select(&:child?)
      children.each_with_index do |op, i|
        next unless op.type == 'korb_value'
        unless i == children.size - 1
          raise "#{@name}: `korb_value #{op.name}@eval` must be the last @eval " \
                "(later siblings may GC) — use korb_ref"
        end
      end
      bad = children.find { |op| !%w[korb_value korb_ref].include?(op.type) }
      raise "#{@name}: @eval type must be korb_value or korb_ref (got #{bad.type})" if bad
    end

    # Staged-child cell expression (negative offset below the advanced
    # cursor).  `slot` is the index among REF children only.
    def child_storage_expr(slot)
      "slots[#{slot - slot_count}]"
    end

    def child_storage_decl(slot)
      ""
    end

    # $name substitution: REF children get slots 0..K-1 (declaration order),
    # $tmps K..; register children are rejected in compute_slot_count.
    def substitute_sp_slots(body)
      slot_map = {}
      ref_children.each_with_index { |op, i| slot_map[op.name] = i }
      tmp_idx = ref_children.size
      scan_body(body) do |match|
        next unless match.start_with?('$')
        name = match[1..]
        unless slot_map.key?(name)
          slot_map[name] = tmp_idx
          tmp_idx += 1
        end
      end

      total_slots = slot_count
      new_body = body.gsub(/
        (
          "(?:[^"\\]|\\.)*"
          | '(?:[^'\\]|\\.)*'
          | \/\/[^\n]*
          | \/\*.*?\*\/
          | \$\w+
        )
      /xm) do |m|
        if m.start_with?('$')
          name = m[1..]
          slot = slot_map[name]
          raise "unknown slot $#{name} in #{@name}" unless slot
          "#{cursor_name}[#{slot - total_slots}]"
        else
          m
        end
      end

      [new_body, total_slots]
    end

    # ---- DISPATCH glue (v2_design §7.3): staging = rooting -------------
    #
    # For each @eval in declaration order:
    #   korb_ref — `slots[off] = UNWRAP(dispatch(child));`  (staged)
    #   korb_value     — `korb_value _c<i> = UNWRAP(dispatch(child));` (register)
    # Body args: KORB_REF_AT(&slots[off]) / _c<i>.
    # DISPATCH for a @eval_all node: dynamic cursor advance + a staging loop
    # (one EVAL/SD per node-type; the SD unrolls with a baked count).
    def build_children_dispatch(kids)
      f = "n->u.#{@name}.#{kids.name}"
      body_args = comma_operands(@operands.map do |op|
        if op.children?       then "_cnt"
        elsif op.storageless? then op.dispatch_default_expr
        elsif op.ref?         then "&n->u.#{@name}.#{op.name}"
        elsif op.node?        then op.dispatch_node_args(@name)
        else                       "n->u.#{@name}.#{op.name}"
        end
      end)
      # @framehdr: reserve KORB_FRAME_HDR meta cells BELOW the staged children
      # (the callee frame's EP / link / identity at base[-2]/base[-3]/base[-4]).
      # The cursor advances by cnt+HDR but only cnt children are dispatched.
      framehdr = @option.include?('@framehdr')
      hdr = framehdr ? ' + KORB_FRAME_HDR' : ''
      # Only the link (base[-3]) is written here: the EP and the identity are the
      # callee entry's (korb_ep_set / korb_id_set).  While this site's arguments
      # are evaluated the cells hold a previous occupant's values; nothing reads
      # them (a frame's env is found through its EP and closed by its exit), and
      # a stale EP was valid when written (every GC zeroes the range above the top).
      lk = frame_link_op
      link = lk ? "n->u.#{@name}.#{lk.name}" : '0'
      zero = framehdr ? "\n          slots[-(intptr_t)_cnt - 2] = #{link};" : ''
      <<~C
      static __attribute__((no_stack_protector)) #{result_type}
      DISPATCH_#{@name}(#{@prefix_args.join(', ')})
      {
      #{dispatch_prologue}    const uint32_t _cnt = #{f}_cnt;
          NODE *const *const _av = #{f};
          slots += _cnt#{hdr};#{zero}
          for (uint32_t _i = 0; _i < _cnt; _i++)
              slots[(intptr_t)_i - (intptr_t)_cnt] = UNWRAP((*_av[_i]->head.dispatcher)(c, _av[_i], slots));
          return EVAL_#{@name}(#{prefix_call_args.join(', ')}#{body_args});
      }
      C
    end

    # @tailcall: gcc 15's SRA of the inlined EVAL's RESULT turns its last `return EVAL_ARG` into a call, so a long
    # chain (node_seq) eats the C stack; without SRA it is a jmp
    def build_eval_dispatch
      return build_eval_seq_dispatch if seq_op
      c = children_op || @operands.any? { it.child? || it.typed&.get } ? build_eval_dispatch_1 : super
      return c unless @option.include?('@tailcall')
      c.sub(/^static __attribute__\(\(no_stack_protector\)\) /) { "#{$&}__attribute__((optimize(\"no-tree-sra\"))) " }
    end

    def build_eval_dispatch_1
      return build_children_dispatch(children_op) if children_op
      child_ops = @operands.select(&:child?)

      ref_slot = {}
      ref_children.each_with_index { |op, i| ref_slot[op.name] = i }

      stage_stmts = child_ops.map do |op|
        field = "n->u.#{@name}.#{op.name}"
        call = "UNWRAP((*#{field}->head.dispatcher)(#{child_dispatch_args(nil, field)}))"
        if op.type == 'korb_ref'
          "    #{child_storage_expr(ref_slot[op.name])} = #{call};"
        else
          "    korb_value _c_#{op.name} = #{call};"
        end
      end.join("\n")

      body_args = comma_operands(@operands.map do |op|
        if op.child?
          if op.type == 'korb_ref'
            "KORB_REF_AT(&#{child_storage_expr(ref_slot[op.name])})"
          else
            "_c_#{op.name}"
          end
        elsif op.storageless?
          op.dispatch_default_expr
        elsif op.ref?
          "&n->u.#{@name}.#{op.name}"
        elsif op.node?
          op.dispatch_node_args(@name)
        elsif op.typed
          op.typed_value("n->u.#{@name}.#{op.name}")   # korb_lit: the field itself, or a read through the cell
        else
          "n->u.#{@name}.#{op.name}"
        end
      end)

      advance = slot_area_prologue.empty? ? "" : "    #{slot_area_prologue}\n"
      <<~C
      static __attribute__((no_stack_protector)) #{result_type}
      DISPATCH_#{@name}(#{@prefix_args.join(', ')})
      {
      #{dispatch_prologue}#{advance}#{stage_stmts}
          return EVAL_#{@name}(#{prefix_call_args.join(', ')}#{body_args});
      }
      C
    end

    # Allocator: identical to the base, but @eval_all operands need two field
    # assignments (array ptr + count) — done via Operand#alloc_assignment.
    # nodes live in the VM's arena (node.c); the embed builders (--build) have `CTX *_ectx`
    def alloc_ctx_param = "struct korb_node_arena *na"
    def alloc_ctx_arg = "na"
    def alloc_ctx_emit = "_ectx->vm->node_arena"

    def build_allocator
      # @ref fields as KORB_REF_INIT does them (an inline cache starts empty, not zeroed: its 0 is a class's klass word)
      unless children_op
        # korb_lit: the cell learns its node (released when the node's unit dies) and the field to fill
        own = @operands.select { it.typed&.own }.map { "    #{it.typed_c(:own, "_n->u.#{@name}.#{it.name}", @name)}\n" }.join
        return super.gsub(/memset\(&(_n->u\.[\w.]+), 0, sizeof\(\1\)\);/) { "KORB_REF_INIT(&#{$1});" }.sub(/^    OPTIMIZE\(_n\);/) { own + $& }
      end
      alloc_ops = @operands.reject { |o| o.ref? || o.storageless? }
      ref_ops = @operands.select(&:ref?)
      sname = "#{@name}_struct"
      <<~C
      NODE *
      ALLOC_#{name}(#{alloc_params}) {
          NODE *_n = #{alloc_node_allocate("sizeof(struct NodeHead) + sizeof(struct #{sname})")};
          _n->head.dispatcher = #{alloc_dispatcher_expr};
          _n->head.dispatcher_name = "DISPATCH_#{@name}";
          _n->head.kind = &kind_#{@name};
      #ifdef ASTRO_NODEHEAD_SLOT_COUNT
          _n->head.slot_count = #{slot_count};
      #endif
      #ifdef ASTRO_NODEHEAD_PARENT
          _n->head.parent = NULL;
      #endif
      #ifdef ASTRO_NODEHEAD_JIT_STATUS
          _n->head.jit_status = JIT_STATUS_Unknown;
      #endif
      #ifdef ASTRO_NODEHEAD_DISPATCH_CNT
          _n->head.dispatch_cnt = 0;
      #endif
          _n->head.flags.has_hash_value = false;
          _n->head.flags.is_specialized = false;
          _n->head.flags.is_specializing = false;
          _n->head.flags.is_dumping = false;
          _n->head.flags.no_inline = #{no_inline? ? true : false};
      #{alloc_ops.map { it.alloc_assignment(name) }.join("\n")}
      #{ref_ops.map { "    KORB_REF_INIT(&_n->u.#{name}.#{it.name});" }.join("\n")}
          OPTIMIZE(_n);
          if (OPTION.record_all) code_repo_add(NULL, _n, false);
          return _n;
      }
      C
    end

    # Hopt: HASH with hash_node_opt recursion and the storageless hints included (EXPERIMENT KORB_TYHINT)
    def build_hopt_func
      lines = @operands.reject(&:eval_seq?).map do |op|
        if op.children?
          fld = "n->u.#{@name}.#{op.name}"
          "    for (uint32_t _i = 0; _i < #{fld}_cnt; _i++) h = hash_merge(h, hash_node_opt(#{fld}[_i]));\n" \
          "    h = hash_merge(h, hash_uint32(#{fld}_cnt));"
        elsif op.tyhint?   # EXPERIMENT PGSITE: a hint of 0 merges nothing, so an unhinted tree hashes as HASH_ does (Hopt == Horg)
          "    { const uint32_t _x = #{op.hint_fn}(n); if (_x) h = hash_merge(h, hash_uint32(_x)); }"
        else
          "    h = hash_merge(h, #{op.hash_call(op.storageless? ? 'n' : "n->u.#{@name}.#{op.name}", kind: :hopt)});"
        end
      end
      <<~C
      static node_hash_t
      HOPT_#{name}(NODE *n)
      {
          node_hash_t h = hash_cstr(#{canonical_name.dump});
      #{lines.join("\n")}
          if (n->head.flags.sd_inl) h = hash_merge(h, hash_uint32(0x5d10u + n->head.flags.sd_inl));
          return h;
      }
      C
    end

    # Structural hash: @eval_all hashes each child + the count via a C loop
    # (the base emits one hash_merge per operand, which can't express a loop).
    def build_hash_func
      return super unless children_op
      lines = @operands.reject(&:storageless?).map do |op|
        if op.children?
          fld = "n->u.#{@name}.#{op.name}"
          "    for (uint32_t _i = 0; _i < #{fld}_cnt; _i++) h = hash_merge(h, hash_node(#{fld}[_i]));\n" \
          "    h = hash_merge(h, hash_uint32(#{fld}_cnt));"
        else
          "    h = hash_merge(h, #{op.hash_call("n->u.#{@name}.#{op.name}", kind: :horg)});"
        end
      end
      <<~C
      static node_hash_t
      HASH_#{name}(NODE *n)
      {
          node_hash_t h = hash_cstr(#{canonical_name.dump});
      #{lines.join("\n")}
          if (n->head.flags.sd_inl) h = hash_merge(h, hash_uint32(0x5d10u + n->head.flags.sd_inl));   /* its own SD (korb_sdi) */
          return h;
      }
      C
    end

    # SD for a @eval_all node: recursively specialize each child, then emit a
    # dispatcher that unrolls the staging with the baked count.
    def build_children_specializer(kids)
      if @option.include? '@noinline'
        return "static void\nSPECIALIZE_#{@name}(FILE *fp, NODE *n, bool is_public)\n{\n    /* do nothing */\n}\n"
      end
      f = "n->u.#{@name}.#{kids.name}"
      child_nodes = []
      args = @operands.map do |op|
        if op.children?
          'fprintf(fp, "        %u", _cnt);'
        else
          cn, arg = op.build_specializer(@name)
          child_nodes << cn if cn   # e.g. SPECIALIZE(block) for a lazy NODE* operand
          arg
        end
      end
      # cursor-advance line(s) emitted into the SD body.  @framehdr nodes must
      # reserve KORB_FRAME_HDR meta cells below the staged children and write the
      # link, exactly like the interpreted dispatcher (build_children_dispatch).
      adv = if @option.include?('@framehdr')
              # The frame link is the FIRST hole this SD allocates, so it is
              # emitted here, before the children's — hole order is allocation
              # order and the desc table is written from the same accumulator.
              # KORUBY_FLINK=0 at codegen: store the plain zero the frame link
              # replaced, everything else unchanged — an A/B for the store alone.
              lk = frame_link_op
              link_emit = if lk && ENV['KORUBY_FLINK'] != '0'
                            if pool_mode?
                              # The link goes to memory as an immediate: a
                              # register-materialized hole (movabs, 10 bytes)
                              # would cost more code than the zero store it
                              # replaces, which shows up as I-cache in tight
                              # loops.  korb_flink_make keeps the baked value
                              # inside the signed 32-bit form this needs.
                              'const uint32_t _flink_hole = astro_hole_alloc(_hf, &_h, ASTRO_HOLE_EMIT, "u.' + @name + '.' + lk.name + '", -1);' + "\n" +
                              '          fprintf(fp, "    HOLE_STORE32(%u, slots[-(intptr_t)%u - 2]);\\n", _flink_hole, _cnt);'
                            else
                              'fprintf(fp, "    slots[-(intptr_t)%u - 2] = %" PRIu64 "U;\\n", _cnt, n->u.' + @name + '.' + lk.name + ');'
                            end
                          else
                            'fprintf(fp, "    slots[-(intptr_t)%u - 2] = 0;\\n", _cnt);'
                          end
              'fprintf(fp, "    slots += %u + KORB_FRAME_HDR;\\n", _cnt);' + "\n" +
              '          ' + link_emit
            else
              'fprintf(fp, "    slots += %u;\\n", _cnt);'
            end
      # Staging of element _i: pool mode reads the child NODE * from a hole
      # and passes the child SD its pool slice; otherwise the baked index.
      stage = if pool_mode?
        <<~C.chomp
                  if (#{f}[_i]->head.flags.no_inline) {
                      fprintf(fp, "    { NODE *const _cn = (NODE *)HOLE_PTR(%u); slots[%d] = UNWRAP((*_cn->head.dispatcher)(c, _cn, slots)); }\\n",
                              astro_hole_alloc(_hf, &_h, ASTRO_HOLE_EMIT_AT, "u.#{@name}.#{kids.name}", (int32_t)_i),
                              (int)_i - (int)_cnt);
                  } else {
                      const uint32_t _k = astro_hole_alloc(_hf, &_h, ASTRO_HOLE_EMIT_AT, "u.#{@name}.#{kids.name}", (int32_t)_i);
                      const uint32_t _o = astro_hole_sub(_hf, &_h, "u.#{@name}.#{kids.name}", (int32_t)_i, #{f}[_i]);
                      fprintf(fp, "    slots[%d] = UNWRAP(%s(c, (NODE *)HOLE_PTR(%u), slots, P + %u));\\n",
                              (int)_i - (int)_cnt, #{f}[_i]->head.dispatcher_name, _k, _o);
                  }
        C
      else
        <<~C.chomp
                  /* no_inline child → indirect call via its stored dispatcher (index
                   * baked); inlinable child → direct call to its baked SD name. */
                  if (#{f}[_i]->head.flags.no_inline)
                      fprintf(fp, "    slots[%d] = UNWRAP(#{f}[%u]->head.dispatcher(c, #{f}[%u], slots));\\n",
                              (int)_i - (int)_cnt, _i, _i);
                  else
                      fprintf(fp, "    slots[%d] = UNWRAP(%s(c, #{f}[%u], slots));\\n",
                              (int)_i - (int)_cnt, #{f}[_i]->head.dispatcher_name, _i);
        C
      end
      <<~C
      static void
      SPECIALIZE_#{@name}(FILE *fp, NODE *n, bool is_public)
      {
          const uint32_t _cnt = #{f}_cnt;
          for (uint32_t _i = 0; _i < _cnt; _i++) SPECIALIZE(fp, #{f}[_i]);
      #{child_nodes.join("\n")}
          const char *dispatcher_name = alloc_dispatcher_name(n);
          n->head.dispatcher_name = dispatcher_name;
      #{sd_pool_open}
          if (astro_emit_sd_comments_p()) {
              fprintf(fp, "// ");
              DUMP(fp, n, true);
              fprintf(fp, "\\n");
          }

          for (uint32_t _i = 0; _i < _cnt; _i++)
              if (!#{f}[_i]->head.flags.no_inline)
                  fprintf(fp, "static inline #{result_type} %s(#{sd_inline_decl_params});\\n", #{f}[_i]->head.dispatcher_name);

          if (!is_public) fprintf(fp, "static inline #{pool_mode? ? 'ASTRO_SD_INLINE_ATTR ' : ''}#{@option.include?('@always_inline') ? '__attribute__((always_inline)) ' : ''}");
          fprintf(fp, "__attribute__((no_stack_protector)) #{result_type}\\n");
      #{sd_signature_emitter}
          fprintf(fp, "{\\n");
      #{sd_pool_prologue_emitter}
          #{adv}
          for (uint32_t _i = 0; _i < _cnt; _i++) {
      #{stage}
          }
          fprintf(fp, "    return %s(#{prefix_call_args.join(', ')}, \\n", korb_sdi_eval_name(n, "#{sd_eval_name}"));
      #{ args.map { |a| "    " + a }.join("\n    fprintf(fp, \",\\n\");\n") }
          fprintf(fp, "\\n    );\\n");
          fprintf(fp, "}\\n\\n");
      #{sd_pool_close}}
      C
    end

    # ---- SD emission: same shape, children direct-called by SD name ----
    def build_specializer
      return build_eval_seq_specializer if seq_op
      return build_children_specializer(children_op) if children_op
      child_ops = @operands.select(&:child?)
      ref_slot = {}
      ref_children.each_with_index { |op, i| ref_slot[op.name] = i }
      # Base Operand#build_specializer (for @eval) interpolates
      # `@owner.child_storage_expr(@sp_slot)` — feed it the REF slot index;
      # register children are handled inline below and never consult it.
      child_ops.each { |op| op.sp_slot = ref_slot[op.name] || 0 }

      child_nodes = []
      args = []
      @operands.each do |op|
        if op.child? && op.type == 'korb_value'
          child_nodes << "    SPECIALIZE(fp, n->u.#{@name}.#{op.name});"
          args << "    fprintf(fp, \"        _c_#{op.name}\");"
        else
          cn, arg = op.build_specializer(@name)
          child_nodes << cn if cn
          args << arg
        end
      end

      setup_emitters = child_ops.map do |op|
        field = "n->u.#{@name}.#{op.name}"
        if op.type == 'korb_ref'
          lhs = child_storage_expr(ref_slot[op.name])
        else
          lhs = "korb_value _c_#{op.name}"
        end
        child_call_emitter(lhs, nil, field, "u.#{@name}.#{op.name}")
      end
      unless slot_area_prologue.empty?
        setup_emitters.unshift("    fprintf(fp, \"    #{slot_area_prologue}\\n\");")
      end

      decls = @operands.find_all(&:node?).map do |op|
        field_name = "n->u.#{@name}.#{op.name}"
        cond = pool_mode? ? "#{field_name} && !#{field_name}->head.flags.no_inline" : field_name
        "    if (#{cond}) { fprintf(fp, \"static inline #{result_type} %s(#{sd_inline_decl_params});\\n\", #{field_name}->head.dispatcher_name); }"
      end

      if @option.include? '@noinline'
        return <<~C
        static void
        SPECIALIZE_#{@name}(FILE *fp, NODE *n, bool is_public)
        {
            /* do nothing */
        }
        C
      end

      <<~C
      static void
      SPECIALIZE_#{@name}(FILE *fp, NODE *n, bool is_public)
      {
      #{ child_nodes.join("\n") }
          const char *dispatcher_name = alloc_dispatcher_name(n);
          n->head.dispatcher_name = dispatcher_name;
      #{sd_pool_open}
          if (astro_emit_sd_comments_p()) {
              fprintf(fp, "// ");
              DUMP(fp, n, true);
              fprintf(fp, "\\n");
          }

      #{ decls.join("\n") }

          if (!is_public) fprintf(fp, "static inline #{pool_mode? ? 'ASTRO_SD_INLINE_ATTR ' : ''}#{@option.include?('@always_inline') ? '__attribute__((always_inline)) ' : ''}");
          fprintf(fp, "__attribute__((no_stack_protector)) #{result_type}\\n");
      #{sd_signature_emitter}
          fprintf(fp, "{\\n");
      #{sd_pool_prologue_emitter}
      #{ setup_emitters.join("\n        ") }
      #{
        if args.empty?
          '          fprintf(fp, "    return EVAL_' + @name + '(' + prefix_call_args.join(', ') + ');\\n");'
        else
          <<~INNER.chomp
                  fprintf(fp, "    return #{sd_eval_name}(#{prefix_call_args.join(', ')}, \\n");
              #{ args.join("\n    fprintf(fp, \",\\n\");\n") }
                  fprintf(fp, "\\n    );\\n");
          INNER
        end
      }
          fprintf(fp, "}\\n\\n");
      #{sd_pool_close}}
      C
    rescue ASTroGen::NodeDef::UnsupportedOperand
      "#define SPECIALIZE_#{@name}  NULL\n"
    end

    class Operand < ASTroGen::NodeDef::Node::Operand
      attr_reader :type

      # `@eval_all` — a variadic run of child nodes staged into consecutive
      # slots (slots ABI only).  Storage is `NODE **<name>` + `uint32_t
      # <name>_cnt`; the body receives only the count (`uint32_t <name>_cnt`),
      # reading the staged values from `slots`.  Lets one node cover any arity
      # (replaces the send0..3 family).  Must be the sole staged operand.
      def initialize(type, name)
        # `@count_profile` (docs/profile_spec.md §3.1): the profile counts this child's dispatches on its own
        @count_profile = name.end_with?('@count_profile')
        name = name.sub(/@count_profile$/, '') if @count_profile
        @children = name.end_with?('@eval_all')
        name = name.sub(/@eval_all$/, '') if @children
        # `korb_value x@eval_seq`: the body gets the chain's last value as x; the node keeps the links (see parse_operands)
        @eval_seq = name.end_with?("@#{EVAL_SEQ_ANN}")
        name = name.delete_suffix("@#{EVAL_SEQ_ANN}") if @eval_seq
        super(type, name)
      end

      # ---- Operand types that decide their own handling (todo.md, user 2026-12-08 「型でわける」) ----
      # Each row states all four: how the value persists (--build: dump → load), what it adds to the profile key Hn,
      # how it is stored at run time and what GC does with it, and how an SD binds it (bind / nopool).
      # Templates: %{f} the NODE field, %{v} the value (get applied to %{f}), %{n} the list's length (LIST_LEN),
      # %{name} the operand's name.
      #   persist: prints the ALLOC argument that rebuilds the value at load (the dump); load: what that does
      #   hn:      the Hn statement, or :none
      #   field:   the NODE field's C type (default: the type); body: the type EVAL takes (default: the type)
      #   get:     the value from the field; gc: :none, or what roots the value; own: the allocator's statement for it
      #   bind:    the SD's binding with pool holes (:hole, `hole` = its argument, [cond, then, else] picks by #if);
      #   nopool:  the same without holes (KORUBY_POOL=0).  :node reads the NODE at run time.  The structure hash
      #            follows from these (sd_binding / typed_hash_call): left out only when never baked as a constant.
      #            :const bakes the value into the SD (`const` = [format, argument]), so it must be in the hash (`hash`).
      #   frame_link: a @framehdr node stores it into the callee's link cell right after advancing the cursor, and the SD
      #            binds that same hole (`frame_link` = its argument); KORUBY_FLINK=0 at codegen falls back to `bind`
      #   lazy:    a non-@framehdr node's SD passes a hole ref ({ref: param type, get: read macro, hole: argument}) and
      #            EVAL_<node>_H reads it at each use, so a hot path that never uses it never loads it
      #   label / dump: the bonsai label (:none) and DUMP's text
      TypeRule = Struct.new(:persist, :load, :hn, :field, :body, :get, :gc, :own, :bind, :hole, :nopool, :const, :hash,
                            :frame_link, :lazy, :label, :dump, keyword_init: true)
      OPERAND_TYPES = {
        # an interned symbol ID (typedef uint32_t)
        'korb_id' => TypeRule.new(
          persist: 'koruby_emit_intern(fp, %{f});', load: 'korb_intern by name (0 stays 0)',
          hn:      'korb_prof_sym(w, %{f});',
          gc:      :none,
          bind:    :hole, hole: 'HOLE_U32(%u)', nopool: :node,
          label:   'korb_label_sym(fp, vm, %{f});',
          dump:    'fprintf(fp, "%u", %{f});'),
        # %{n} IDs packed as uint32 in a const char * (typedef); allocated with the AST
        'korb_id_list' => TypeRule.new(
          persist: 'koruby_emit_syms(fp, %{f}, %{n});', load: 'korb_embed_syms interns each name',
          hn:      'korb_prof_syms(w, (const uint32_t *)(const void *)%{f}, %{n});',
          gc:      :none,
          bind:    :hole, hole: '(const char *)HOLE_PTR(%u)', nopool: :node,
          label:   'korb_label_syms(fp, vm, (const uint32_t *)(const void *)%{f}, %{n});',
          dump:    'astro_fprintf_cstr(fp, %{f});'),
        # node_binding's scope table [L, ns..., (id, depth, slot)*%{n}]: only the first of each triple is an ID
        'korb_id_scope' => TypeRule.new(
          persist: 'koruby_emit_binding_scope(fp, %{f}, %{n});', load: 'korb_embed_binding_scope interns the IDs only',
          hn:      :none,
          gc:      :none,
          bind:    :hole, hole: '(const char *)HOLE_PTR(%u)', nopool: :node,
          label:   :none,
          dump:    'astro_fprintf_cstr(fp, %{f});'),
        # a literal object made at load (docs/literal_serialize.md): with a pinned space the field is the value,
        # without it the address of its cell in the VM's literal table
        'korb_lit' => TypeRule.new(
          persist: 'koruby_emit_serialized(fp, "korb_lit", korb_lit_dump, %{v});', load: 'korb_lit_cell, filled by korb_lit_load',
          hn:      :none,
          field:   'korb_lit_slot_t', body: 'korb_value', get: 'KORB_LIT_GET(%{f})',
          gc:      'the literal table cell roots it (released with the node unit)', own: 'korb_lit_own(&%{f}, _n);',
          bind:    :hole, hole: ['ARO_GC_HAS_PIN_SPACE', '(korb_value)HOLE_U64(%u)', '*(korb_value *)HOLE_PTR(%u)'],
          nopool:  :node,
          label:   'korb_label_value(fp, vm, %{v});',
          dump:    'fputs("<%{name}>", fp);'),
        # a source line for diagnostics (raise sites, warnings): out of the hash so nodes on different lines share SDs
        'korb_line' => TypeRule.new(
          persist: 'fprintf(fp, "%uU", %{f});', load: 'the number',
          hn:      :none,
          gc:      :none,
          bind:    :hole, hole: 'HOLE_U32(%u)', nopool: :node,
          label:   :none,
          dump:    'fprintf(fp, "%u", %{f});'),
        # the frame link word (context.h, korb_flink_make: line + distance to the enclosing frame); depends on the
        # enclosing frame's layout, so a hole in pool mode; KORUBY_POOL=0 bakes it and hashes it
        'korb_flink' => TypeRule.new(
          persist: 'fprintf(fp, "%lluULL", (unsigned long long)%{f});', load: 'the number',
          hn:      :none,
          gc:      :none,
          bind:    :hole, hole: '(uint64_t)HOLE_U64(%u)',
          nopool:  :const, const: ['(korb_value)%lluULL', '(unsigned long long)%{f}'], hash: 'hash_uint64(%{f})',
          frame_link: '(korb_value)HOLE_U64(%u)',
          lazy:    { ref: 'korb_flink_ref', get: 'KORB_FLINK_GET', hole: 'KORB_FLINK_HOLE(%u)' },
          label:   :none,
          dump:    'fprintf(fp, "%lluULL", (unsigned long long)%{f});'),
      }.freeze
      OPERAND_TYPES.each do |ty, r|
        %i[persist load hn gc bind nopool label dump].each { |k| raise "OPERAND_TYPES #{ty}: no #{k}" if r[k].nil? }
        raise "OPERAND_TYPES #{ty}: bind :hole needs hole" if r.bind == :hole && !r.hole
        raise "OPERAND_TYPES #{ty}: :const needs const and hash" if [r.bind, r.nopool].include?(:const) && !(r.const && r.hash)
      end

      # the length of a list-typed operand, from the node's other operands
      LIST_LEN = {
        %w[node_call_kw kw_syms]   => 'n->u.node_call_kw.argv_cnt - 1U - n->u.node_call_kw.pos_argc',
        %w[node_send_kw kw_syms]   => 'n->u.node_send_kw.argv_cnt - 1U - n->u.node_send_kw.pos_argc',
        %w[node_undef mids]        => 'n->u.node_undef.cnt',
        %w[node_binding nest_syms] => 'n->u.node_binding.nest_cnt',
        %w[node_nesting name_syms] => 'n->u.node_nesting.name_cnt',
        %w[node_binding name_syms] => 'n->u.node_binding.name_cnt',
      }.freeze

      def typed = OPERAND_TYPES[@type]

      # a typed operand's template, filled for the field `f` of node `node_name` (nil when the type has none)
      def typed_c(key, f, node_name)
        t = typed[key]
        return nil if t.nil? || t == :none
        if t.include?('%{n}')
          n = LIST_LEN[[node_name.to_s, self.name]] or raise "#{node_name}.#{self.name}: #{@type} has no length in LIST_LEN"
          t = t.gsub('%{n}', n.include?(' ') ? "(#{n})" : n)
        end
        t.gsub('%{v}', typed_value(f)).gsub('%{f}', f).gsub('%{name}', self.name)
      end

      def typed_value(f) = typed&.get ? typed.get.gsub('%{f}', f) : f

      # The one place the hash and the SD agree: how this mode binds the value, and so whether the hash may leave it out
      def sd_binding
        return typed.nopool unless pool_mode?
        return :frame_link if typed.frame_link && @owner.framehdr? && ENV['KORUBY_FLINK'] != '0'
        return :lazy if typed.lazy && !@owner.framehdr?
        typed.bind
      end
      HOLE_BINDINGS = %i[hole frame_link lazy].freeze
      def typed_hash_call(val)
        b = sd_binding
        return '0' if HOLE_BINDINGS.include?(b) || b == :node
        raise "#{@owner&.name}.#{name}: #{@type} is bound as #{b.inspect} but has no hash" unless b == :const && typed.hash
        typed.hash.gsub('%{f}', val)
      end

      # the SD's argument, as sd_binding says
      def typed_hole_arg(node_name)
        f = "n->u.#{node_name}.#{self.name}"
        one = ->(h) { "    fprintf(fp, \"        #{h}\", astro_hole_alloc(_hf, &_h, ASTRO_HOLE_EMIT, \"u.#{node_name}.#{self.name}\", -1));" }
        case sd_binding
        when :node
          "    fprintf(fp, \"        #{typed_value(f)}\");"
        when :const
          "    fprintf(fp, \"        #{typed.const[0]}\", #{typed.const[1].gsub('%{f}', f)});"
        when :frame_link   # the hole the cursor advance allocated (build_children_specializer)
          "    fprintf(fp, \"        #{typed.frame_link}\", _flink_hole);"
        when :lazy
          one[typed.lazy[:hole]]
        when :hole
          h = typed.hole
          h.is_a?(Array) ? "#if #{h[0]}\n#{one[h[1]]}\n#else\n#{one[h[2]]}\n#endif" : one[h]
        else
          raise "#{node_name}.#{self.name}: #{@type} has no SD binding #{sd_binding.inspect}"
        end
      end

      def children? = @children
      def eval_seq? = @eval_seq
      attr_writer :seq_link
      def seq_link? = @seq_link
      def count_profile? = @count_profile
      attr_writer :count_profile
      # EXPERIMENT KORB_TYHINT: `korb_tyhint_t ty` is storageless — 0 in DISPATCH, korb_tyhint_of(n) baked by SPECIALIZE, in Hopt only
      def tyhint? = @type == 'korb_tyhint_t' || @type == 'korb_sitehint_t'   # EXPERIMENT PGSITE: the site hint rides the same path
      def hint_fn = @type == 'korb_sitehint_t' ? 'korb_sitehint_of' : 'korb_tyhint_of'
      def storageless? = tyhint? || eval_seq? || super
      def dispatch_default_expr = tyhint? ? (@type == 'korb_tyhint_t' ? 'KORB_DISPATCH_KIND(n)' : '0') : super

      def storage_type = children? ? 'NODE **' : typed&.field || super

      def eval_param
        return "uint32_t #{name}_cnt" if children?
        return "#{typed.body} #{name}" if typed&.body
        super
      end

      def struct_field_join
        return "NODE **#{name}; uint32_t #{name}_cnt" if children?
        super
      end

      # allocator parameter list contribution (array ptr + count).
      def join
        return "NODE **#{name}, uint32_t #{name}_cnt" if children?
        super
      end

      # not a single NODE* — structural passes handle it via the count loop.
      def node? = children? ? false : super

      # allocator assignments (two fields for @eval_all).
      def alloc_assignment(node_name)
        if children?
          "    _n->u.#{node_name}.#{name} = #{name};\n" \
          "    _n->u.#{node_name}.#{name}_cnt = #{name}_cnt;"
        else
          "    _n->u.#{node_name}.#{name} = #{name};"
        end
      end

      def hash_call(val, kind: :horg)
        # EXPERIMENT PGSITE: a hint of 0 contributes what Horg gets (0), so a body without hints keeps Hopt == Horg
        return(kind == :hopt ? "(#{hint_fn}(#{val}) ? hash_uint32(#{hint_fn}(#{val})) : 0)" : '0') if tyhint?
        return typed_hash_call(val) if typed   # out of the hash unless sd_binding bakes it
        case @type
        when 'struct korb_callcache *', 'struct korb_ivcache *', 'struct korb_ivgcache *', 'struct korb_cvcache *', 'struct korb_constcache *', 'struct korb_gvarcache *', 'struct korb_cpcache *', 'struct korb_fscache *', 'struct korb_inlcache *', 'struct korb_supcache *', 'struct korb_oncecell *', 'struct korb_oncecell *'
          '0'   # mutable runtime cache — not part of structure
        when 'korb_value'
          # Symbol literals are runtime-ref'd by the SD (build_specializer), so
          # exclude the per-process ID from the hash: structurally identical
          # sym lits share one SD and the store binds across intern orders.
          return super if child?
          "(SYMBOL_P(#{val}) ? hash_uint64(0xCu) : hash_uint64((uint64_t)(uintptr_t)(#{val})))"
        else
          super
        end
      end

      def build_dumper(node_name)
        if children?
          f = "n->u.#{node_name}.#{name}"
          return "        fprintf(fp, \"[\");\n" \
                 "        for (uint32_t _i = 0; _i < #{f}_cnt; _i++) { if (_i) fprintf(fp, \", \"); DUMP(fp, #{f}[_i], oneline); }\n" \
                 "        fprintf(fp, \"]\");"
        end
        return "        #{typed_c(:dump, "n->u.#{node_name}.#{name}", node_name)}" if typed
        case @type
        when 'struct korb_callcache *', 'struct korb_ivcache *', 'struct korb_ivgcache *', 'struct korb_cvcache *', 'struct korb_constcache *', 'struct korb_gvarcache *', 'struct korb_cpcache *', 'struct korb_fscache *', 'struct korb_inlcache *', 'struct korb_supcache *', 'struct korb_oncecell *'
          "        fprintf(fp, \"<cc>\");"
        else
          super
        end
      end

      CACHE_TYPES = ['struct korb_callcache *', 'struct korb_ivcache *', 'struct korb_ivgcache *', 'struct korb_cvcache *', 'struct korb_constcache *', 'struct korb_gvarcache *', 'struct korb_cpcache *', 'struct korb_fscache *',
                     'struct korb_inlcache *', 'struct korb_supcache *', 'struct korb_oncecell *'].freeze

      # Pool mode: everything the SD used to read from the NODE at runtime.
      # (Symbol literals are decided at emission time — see build_specializer.)
      def hole?
        return HOLE_BINDINGS.include?(sd_binding) if typed
        return false if child? || children? || eval_seq?
        CACHE_TYPES.include?(@type) ||
          %w[void\ * const\ char\ * korb_value].include?(@type) || node?
      end

      def build_specializer(name)
        return nil, "    fprintf(fp, \"        %uu\", (unsigned)#{hint_fn}(n));" if tyhint?
        return nil, typed_hole_arg(name) if typed
        # Bare korb_value operand (node_lit): Symbol literals are per-process
        # interned IDs, so baking the raw bits breaks any consumer with a
        # different intern order (--build exes rebuild the AST without
        # parsing).  Runtime-ref symbols (a hole in pool mode); other
        # immediates bake as constants.
        if !child? && @type == 'korb_value'
          sym_ref = if pool_mode?
            "        fprintf(fp, \"        (korb_value)HOLE_U64(%u)\", astro_hole_alloc(_hf, &_h, ASTRO_HOLE_EMIT, \"u.#{name}.#{self.name}\", -1));\n"
          else
            "        fprintf(fp, \"        n->u.#{name}.#{self.name}\");\n"
          end
          return nil,
            "    if (SYMBOL_P(n->u.#{name}.#{self.name}))\n" +
            sym_ref +
            "    else\n" \
            "        fprintf(fp, \"        (korb_value)0x%lxL\", (long)n->u.#{name}.#{self.name});"
        end
        # Pool mode: the base class routes every hole? operand (caches,
        # void *, byte arrays, lazy children) to HOLE_*; typed operands returned above.
        return super if pool_mode? && !(child? && @type == 'korb_ref')
        # Staged (korb_ref) @eval: the EVAL arg is a korb_ref to the
        # staging cell, mirroring the DISPATCH glue (the base default
        # would pass the bare cell expression).
        if child? && @type == 'korb_ref'
          cn = "    SPECIALIZE(fp, n->u.#{name}.#{self.name});"
          arg = "    fprintf(fp, \"        KORB_REF_AT(&#{owner.child_storage_expr(sp_slot)})\");"
          return cn, arg
        end
        case @type
        when 'struct korb_callcache *', 'struct korb_ivcache *', 'struct korb_ivgcache *', 'struct korb_cvcache *', 'struct korb_constcache *', 'struct korb_gvarcache *', 'struct korb_cpcache *', 'struct korb_fscache *', 'struct korb_inlcache *', 'struct korb_supcache *', 'struct korb_oncecell *'
          # @ref operand stored inline in the union; pass its address.
          return nil, "    fprintf(fp, \"        &n->u.#{name}.#{self.name}\");"
        when 'const char *'
          # String literal bytes may contain NULs; astro_fprint_cstr would
          # truncate (docs: feedback_astro_cstr_truncation).  Always emit a
          # runtime reference instead of baking the literal.
          return nil, "    fprintf(fp, \"        n->u.#{name}.#{self.name}\");"
        when 'void *'
          # Per-process pointer (parse-built descriptor arrays): the base
          # class bakes NULL, which forced every such node to be @noinline —
          # and a @noinline node dispatches its CHILDREN through the
          # interpreter even inside AOT code (optcarrot: massign rhs ~3%).
          # The hash already folds void* to a constant, so reference the
          # node field at runtime instead.
          return nil, "    fprintf(fp, \"        n->u.#{name}.#{self.name}\");"
        else
          super
        end
      end

      # --build embedding (_embed.c).  The framework default covers scalars and
      # NODE* children; everything koruby adds on top — symbol IDs, NUL-bearing
      # byte arrays, @eval_all, and the parse-built structures behind `void *`
      # operands — routes through the hand-written koruby_emit_* helpers
      # (node_embed.c), whose printed expressions re-intern via `_ectx` at exe
      # startup (the builder is emitted with a `CTX *_ectx` parameter).

      # const char* byte buffers (may contain NULs) with their length field.
      BYTES_LEN = {
        %w[node_str bytes]        => 'len',
        %w[node_str_frozen bytes] => 'len',
        %w[node_str_chilled bytes] => 'len',
        %w[node_str_frozen_dbg bytes] => 'len',
        %w[node_str_chilled_dbg bytes] => 'len',
        %w[node_str_freeze_lit bytes] => 'len',
        %w[node_str_enc bytes]    => 'len',
        %w[node_aref_str bytes]   => 'len',
        %w[node_regexp bytes]     => 'len',
      }.freeze

      # void* operands → emit helper + optional count expression (%{f} = field).
      VOIDP_EMIT = {
        %w[node_def opt_defaults] =>
          ['koruby_emit_opt_defaults', 'n->u.node_def.params_cnt - n->u.node_def.req_cnt'],
        %w[node_singleton_def opt_defaults] =>
          ['koruby_emit_opt_defaults', 'n->u.node_singleton_def.params_cnt - n->u.node_singleton_def.req_cnt'],
        %w[node_entry opt_defaults] =>
          ['koruby_emit_opt_defaults', 'n->u.node_entry.params_cnt - n->u.node_entry.req_cnt'],
        %w[node_def kw_info]              => ['koruby_emit_kw_info', nil],
        %w[node_singleton_def kw_info]    => ['koruby_emit_kw_info', nil],
        %w[node_entry kw_info]            => ['koruby_emit_kw_info', nil],
        %w[node_def param_info]           => ['koruby_emit_param_info', nil],
        %w[node_singleton_def param_info] => ['koruby_emit_param_info', nil],
        %w[node_entry param_info]         => ['koruby_emit_param_info', nil],
        %w[node_def locals_info]           => ['koruby_emit_locals_info', nil],
        %w[node_singleton_def locals_info] => ['koruby_emit_locals_info', nil],
        %w[node_entry locals_info]         => ['koruby_emit_locals_info', nil],
        %w[node_entry destructure_spec] =>
          ['koruby_emit_u8s', 'n->u.node_entry.destr_len'],
        %w[node_entry cap_ns]     => ['koruby_emit_u16s', 'n->u.node_entry.cap_depth'],
        %w[node_massign offsets]  => ['koruby_emit_i32s', 'n->u.node_massign.ntargets'],
        %w[node_massign_splat offsets] =>
          ['koruby_emit_i32s', 'n->u.node_massign_splat.npre + 1U + n->u.node_massign_splat.npost'],
        %w[node_massign_het descs] => ['koruby_emit_het_descs', 'n->u.node_massign_het.nt'],
        %w[node_attr descs]        => ['koruby_emit_attr_descs', 'n->u.node_attr.count'],
        %w[node_attr names]        => ['koruby_emit_syms', 'n->u.node_attr.nnames'],
        %w[node_match_pred desc]   => ['koruby_emit_pat', nil],
        %w[node_match_req desc]    => ['koruby_emit_pat', nil],
      }.freeze

      def build_emit_ast(node_name)
        return super if ref? || storageless?
        field = "n->u.#{node_name}.#{self.name}"
        if children?
          # Prints BOTH ALLOC args (array expr + count) — @eval_all is the sole
          # operand contributing two parameters.
          return "    koruby_emit_children(fp, #{field}, #{field}_cnt);"
        end
        return "    #{typed_c(:persist, field, node_name)}" if typed
        case storage_type
        when 'korb_value'
          "    koruby_emit_value(fp, #{field});"
        when 'const char *'
          if (len = BYTES_LEN[[node_name, self.name]])
            "    koruby_emit_cstr_len(fp, #{field}, n->u.#{node_name}.#{len});"
          else
            super   # NUL-terminated diagnostic strings (what / name)
          end
        when 'void *'
          helper, cnt = VOIDP_EMIT[[node_name, self.name]]
          unless helper
            raise ASTroGen::NodeDef::UnsupportedOperand,
                  "void * #{node_name}.#{self.name} has no embed emitter"
          end
          cnt ? "    #{helper}(fp, #{field}, #{cnt});" : "    #{helper}(fp, #{field});"
        else
          super
        end
      end
    end
  end
end
