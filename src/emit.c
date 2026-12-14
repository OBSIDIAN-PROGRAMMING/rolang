/*
 * RoLang -> C code generation. See emit.h for the mapping.
 * This file is textually included by rolang.c (single translation
 * unit, just after the checker), so it sees the AST and the
 * checker's type helpers directly.
 *
 * Emission model: several open_memstream buffers (prelude, type
 * structs, formatters, io builtins, prototypes, bodies, defer
 * thunks, globals init, main) are assembled in dependency order at
 * the end. Expression emission is type-directed (expected type),
 * mirroring the checker's inference over a variable-type env.
 * Strings are char*, arrays are heap structs, objects are heap
 * structs with f_<field> members, Results are by-value structs.
 * User identifiers are mangled: variables v_<name>, fields f_<name>,
 * functions ro_fn_<name>, methods ro_m_<Class>_<name>,
 * constructors ro_ctor_<Class>.
 */

#include "emit.h"
#if defined(_WIN32) && !defined(EM_FORCE_TMPFILE)
#define EM_FORCE_TMPFILE 1
#endif

/* ------------------------------------------------------------------ */
/* Emitter state                                                       */
/* ------------------------------------------------------------------ */

typedef struct {
    Program *prog;
    FILE *out;                  /* current stream */
    FILE *f_prelude, *f_types, *f_fmt, *f_globdecl, *f_io;
    FILE *f_proto, *f_body, *f_thunks, *f_globinit, *f_main;
    char *b_prelude, *b_types, *b_fmt, *b_globdecl, *b_io;
    char *b_proto, *b_body, *b_thunks, *b_globinit, *b_main;
    size_t n_prelude, n_types, n_fmt, n_globdecl, n_io;
    size_t n_proto, n_body, n_thunks, n_globinit, n_main;
    int indent;
    int temp_counter;
    int defer_counter;
    int in_function_top;
    int in_globinit;            /* emitting ro_globals_init (top-level statements) */
    int fn_base_depth;          /* var_mark_depth at function top level */
    int cur_depth_reg;          /* current body is a plain function whose
                                   call depth travels in __ro_depth */
    char *gui_handles[16];      /* stack of RoGuiWin* var names (ST_CLOSE) */
    int gui_depth;
    char *sock_handles[16];     /* stack of RoSock var names (socket ops) */
    int sock_ids[16];
    int sock_depth;
    char *esp_handles[16];      /* stack of RoEsp var names (esp32 ops) */
    char *flip_handles[16];     /* stack of RoFlip var names (flipper ops) */
    int flip_depth;
    int esp_ids[16];
    int esp_depth;
    const char *cur_ret_type;
    int cur_is_result;
    int loop_depth;
    struct EmVar { char *name; char *type; int is_mutable; char *gen_origin; int is_rowval; char *job_ret; int job_kind; } *vars;
    int var_count, var_cap;
    /* Ref-typed locals/params/self owned by the current function,
     * released at __cleanup. Names are C names (v_<name>). */
    char **owned;
    int owned_count, owned_cap;
    char **owned_types;
    char **owned_gen;   /* GenCl origin per owned entry, or NULL */
    int var_mark[128];
    int owned_marks[128];   /* owned_count at each var_mark push */
    int var_mark_depth;
    /* ST_LET initializer context for EX_CLOSURE capture emission: the
     * name being declared (its C slot is uninitialized/stale while its
     * own initializer runs) and whether the lambda body references it. */
    const char *let_name;
    int let_self_patch;
} Emitter;

static Emitter *g_em;

static int em_is_array_type(const char *t) { return t && t[0] == '['; }
static int em_is_result_type(const char *t) { return t && strncmp(t, "Result[", 7) == 0; }

/* malloc'd strings (leaked deliberately: the compiler is short-lived). */
static char *em_type_suffix(const char *t) {
    StrBuf sb = {0};
    for (const char *p = t; *p; p++) {
        char c = *p;
        int alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '_';
        sb_putc(&sb, alnum ? c : '_');
    }
    return sb.buf ? sb.buf : xstrdup("");
}

static int em_is_fn_type(const char *t) { return t && strncmp(t, "fn(", 3) == 0; }
static int em_is_lambda_name(const char *name) {
    return name && strncmp(name, "__lambda_", 9) == 0;
}

/* Parse a canonical fn type "fn(T1,...)->R" (depth-aware).
 * Outputs malloc'd param-type array (may be NULL when n==0) and ret.
 * Returns 0 on malformed input. */
static int em_fn_sig_parse(const char *t, char ***params_out, int *n_out, char **ret_out) {
    *params_out = NULL; *n_out = 0; *ret_out = xstrdup("void");
    if (!em_is_fn_type(t)) return 0;
    const char *s = t + 3;
    const char *rp = NULL;
    int depth = 1;
    for (const char *q = s; *q; q++) {
        if (*q == '(') depth++;
        else if (*q == ')') { if (--depth == 0) { rp = q; break; } }
    }
    if (!rp || strncmp(rp + 1, "->", 2) != 0) return 0;
    char **pts = NULL;
    int npt = 0, pcap = 0;
    const char *seg = s;
    int d2 = 0;
    for (const char *q = s; q <= rp; q++) {
        if (q == rp || (*q == ',' && d2 == 0)) {
            if (q > seg) {
                if (npt >= pcap) {
                    pcap = pcap ? pcap * 2 : 4;
                    pts = xrealloc(pts, (size_t)pcap * sizeof(char *));
                }
                pts[npt++] = xstrndup(seg, (size_t)(q - seg));
            }
            seg = q + 1;
            continue;
        }
        if (*q == '(' || *q == '[') d2++;
        else if (*q == ')' || *q == ']') d2--;
    }
    free(*ret_out);
    *ret_out = xstrdup(rp + 3);
    *params_out = pts;
    *n_out = npt;
    return 1;
}

static char *em_closure_struct_name(const char *t) {
    char *suf = em_type_suffix(t);
    char *out = xmalloc(strlen(suf) + 9);
    sprintf(out, "Closure_%s", suf);
    free(suf);
    return out;
}

/* C identifier names for generic canonical type strings (B10):
 * "Box<i64>" -> "Class_Box_i64_" (suffix mapping drops <>/commas). */
static char *em_class_cname(const char *t) {
    char *s = em_type_suffix(t);
    char *out = xmalloc(strlen(s) + 8);
    sprintf(out, "Class_%s", s);
    free(s);
    return out;
}

static char *em_enum_cname(const char *t) {
    char *s = em_type_suffix(t);
    char *out = xmalloc(strlen(s) + 7);
    sprintf(out, "Enum_%s", s);
    free(s);
    return out;
}

static const char *g_em_expected;          /* expected-type hint (B10) */
static void em_prototype(FuncDef *fn);     /* fwd: for lazy clone protos */
static void em_ensure_class_protos(ClassDef *cd); /* fwd: ctor+dispatcher protos */

/* Canonical fn type of a FuncDef (for lambdas: parameters + return). */
static char *em_fn_type_of_func(FuncDef *fn) {
    StrBuf sb = {0};
    sb_puts(&sb, "fn(");
    for (int i = 0; i < fn->param_count; i++) {
        if (i) sb_puts(&sb, ",");
        sb_puts(&sb, fn->param_types[i]);
    }
    sb_puts(&sb, ")->");
    sb_puts(&sb, fn->ret_type ? fn->ret_type : "void");
    return sb.buf;
}

static char *em_array_struct_name(const char *t) {
    char *inner = ct_inner_type(t);
    char *suf = em_type_suffix(inner);
    char *out = xmalloc(strlen(suf) + 6);
    sprintf(out, "Arr_%s", suf);
    return out;
}

static char *em_result_struct_name(const char *t) {
    char *vt = NULL, *ek = NULL;
    char *suf;
    char *out;
    if (!result_type_parts(t, &vt, &ek)) return xstrdup("Res_unknown");
    suf = em_type_suffix(vt);
    out = xmalloc(strlen(suf) + 6);
    sprintf(out, "Res_%s", suf);
    return out;
}

/* C base type (no pointer stars) for a RoLang type. */
static char *em_ctype_base(const char *t) {
    if (!t) return xstrdup("void");
    if (strcmp(t, "void") == 0) return xstrdup("void");
    if (strcmp(t, "i64") == 0 || strcmp(t, "char") == 0) return xstrdup("int64_t");
    if (strcmp(t, "u64") == 0) return xstrdup("uint64_t");
    if (strcmp(t, "i8") == 0) return xstrdup("int8_t");
    if (strcmp(t, "i16") == 0) return xstrdup("int16_t");
    if (strcmp(t, "i32") == 0) return xstrdup("int32_t");
    if (strcmp(t, "u8") == 0) return xstrdup("uint8_t");
    if (strcmp(t, "u16") == 0) return xstrdup("uint16_t");
    if (strcmp(t, "u32") == 0) return xstrdup("uint32_t");
    if (strcmp(t, "f32") == 0) return xstrdup("float");
    if (strcmp(t, "f64") == 0) return xstrdup("double");
    if (strcmp(t, "bool") == 0) return xstrdup("_Bool");
    if (strcmp(t, "hasher") == 0 || strcmp(t, "json") == 0 || strcmp(t, "map") == 0 || strcmp(t, "job") == 0 ||
        strcmp(t, "lock") == 0 || strcmp(t, "event") == 0 || strcmp(t, "semaphore") == 0 ||
        strcmp(t, "condition") == 0 || strcmp(t, "barrier") == 0 || strcmp(t, "queue") == 0 ||
        strcmp(t, "shared") == 0 || strcmp(t, "response") == 0 || strcmp(t, "table") == 0) return xstrdup("void*");
    if (strcmp(t, "string") == 0 || strcmp(t, "code") == 0 || strcmp(t, "unknown") == 0) return xstrdup("char*");
    if (em_is_array_type(t)) return xstrdup("struct placeholder");
    if (em_is_result_type(t)) return xstrdup("struct placeholder");
    {
        char *cn = em_class_cname(t);
        char *out = xmalloc(strlen(cn) + 9);
        sprintf(out, "struct %s", cn);
        free(cn);
        return out;
    }
}

/* Full C type spelling (with * for array/class pointers). */
static char *em_ctype(const char *t) {
    char *base;
    char *out;
    if (!t) return xstrdup("void");
    if (strcmp(t, "void") == 0) return xstrdup("void");
    if (strcmp(t, "i64") == 0 || strcmp(t, "char") == 0) return xstrdup("int64_t");
    if (strcmp(t, "u64") == 0) return xstrdup("uint64_t");
    if (strcmp(t, "i8") == 0) return xstrdup("int8_t");
    if (strcmp(t, "i16") == 0) return xstrdup("int16_t");
    if (strcmp(t, "i32") == 0) return xstrdup("int32_t");
    if (strcmp(t, "u8") == 0) return xstrdup("uint8_t");
    if (strcmp(t, "u16") == 0) return xstrdup("uint16_t");
    if (strcmp(t, "u32") == 0) return xstrdup("uint32_t");
    if (strcmp(t, "f32") == 0) return xstrdup("float");
    if (strcmp(t, "f64") == 0) return xstrdup("double");
    if (strcmp(t, "bool") == 0) return xstrdup("_Bool");
    if (strcmp(t, "hasher") == 0 || strcmp(t, "json") == 0 || strcmp(t, "map") == 0 || strcmp(t, "job") == 0 ||
        strcmp(t, "lock") == 0 || strcmp(t, "event") == 0 || strcmp(t, "semaphore") == 0 ||
        strcmp(t, "condition") == 0 || strcmp(t, "barrier") == 0 || strcmp(t, "queue") == 0 ||
        strcmp(t, "shared") == 0 || strcmp(t, "response") == 0 || strcmp(t, "table") == 0) return xstrdup("void*");
    if (strcmp(t, "string") == 0 || strcmp(t, "code") == 0 || strcmp(t, "unknown") == 0) return xstrdup("char*");
    if (em_is_array_type(t)) {
        char *s = em_array_struct_name(t);
        out = xmalloc(strlen(s) + 10);
        sprintf(out, "struct %s *", s);
        return out;
    }
    if (em_is_result_type(t)) {
        char *s = em_result_struct_name(t);
        out = xmalloc(strlen(s) + 9);
        sprintf(out, "struct %s", s);
        return out;
    }
    (void)base;
    if (em_is_fn_type(t)) {
        char *s = em_closure_struct_name(t);
        out = xmalloc(strlen(s) + 10);
        sprintf(out, "struct %s *", s);
        free(s);
        return out;
    }
    if (find_enum_fwd(t)) {
        char *cn = em_enum_cname(t);
        char *o = xmalloc(strlen(cn) + 10);
        sprintf(o, "struct %s *", cn);
        free(cn);
        return o;
    }
    if (find_iface(t)) {
        /* Interface-typed values carry no struct of their own; the
         * receiver is passed as void* and dispatched by klass tag. */
        return xstrdup("void*");
    }
    (void)0;
    {
        char *cn = em_class_cname(t);
        char *o = xmalloc(strlen(cn) + 10);
        sprintf(o, "struct %s *", cn);
        free(cn);
        return o;
    }
}

/* ------------------------------------------------------------------ */
/* Struct registry + emission (types/formatters streams)               */
/* ------------------------------------------------------------------ */

static char **g_emitted;
static int g_emitted_count, g_emitted_cap;

static int em_struct_seen(const char *name) {
    for (int i = 0; i < g_emitted_count; i++)
        if (strcmp(g_emitted[i], name) == 0) return 1;
    return 0;
}

static void em_struct_mark(const char *name) {
    if (em_struct_seen(name)) return;
    if (g_emitted_count >= g_emitted_cap) {
        g_emitted_cap = g_emitted_cap ? g_emitted_cap * 2 : 64;
        g_emitted = xrealloc(g_emitted, (size_t)g_emitted_cap * sizeof(char *));
    }
    g_emitted[g_emitted_count++] = xstrdup(name);
}

static FILE *em_switch(FILE *to) {
    FILE *prev = g_em->out;
    g_em->out = to;
    return prev;
}

static void em_emit_struct_for(const char *t);
static char *em_elem_fmt_name(const char *t);

/* Name of the scalar formatter for an element type (prelude fns) or the
 * per-type formatter for container types. */
static char *em_elem_fmt_name(const char *t) {
    char *out;
    if (!t) return xstrdup("ro_fmt_void");
    if (strcmp(t, "i64") == 0) return xstrdup("ro_fmt_i64");
    if (strcmp(t, "u64") == 0) return xstrdup("ro_fmt_u64");
    if (strcmp(t, "i8") == 0) return xstrdup("ro_fmt_i8");
    if (strcmp(t, "u8") == 0) return xstrdup("ro_fmt_u8");
    if (strcmp(t, "i16") == 0) return xstrdup("ro_fmt_i16");
    if (strcmp(t, "u16") == 0) return xstrdup("ro_fmt_u16");
    if (strcmp(t, "i32") == 0) return xstrdup("ro_fmt_i32");
    if (strcmp(t, "u32") == 0) return xstrdup("ro_fmt_u32");
    if (strcmp(t, "f32") == 0) return xstrdup("ro_fmt_f32");
    if (strcmp(t, "f64") == 0) return xstrdup("ro_fmt_f64");
    if (strcmp(t, "bool") == 0) return xstrdup("ro_fmt_bool");
    if (strcmp(t, "char") == 0) return xstrdup("ro_fmt_char");
    if (strcmp(t, "string") == 0 || strcmp(t, "code") == 0 || strcmp(t, "unknown") == 0) return xstrdup("ro_fmt_str");
    if (strcmp(t, "table") == 0) return xstrdup("ro_fmt_table");
    if (strcmp(t, "response") == 0) return xstrdup("ro_fmt_resp");
    if (em_is_array_type(t)) {
        char *s = em_array_struct_name(t);
        out = xmalloc(strlen(s) + 10);
        sprintf(out, "ro_fmt_%s", s);
        return out;
    }
    if (em_is_result_type(t)) {
        char *s = em_result_struct_name(t);
        out = xmalloc(strlen(s) + 10);
        sprintf(out, "ro_fmt_%s", s);
        return out;
    }
    if (em_is_fn_type(t)) {
        char *s = em_closure_struct_name(t);
        out = xmalloc(strlen(s) + 10);
        sprintf(out, "ro_fmt_%s", s);
        free(s);
        return out;
    }
    if (find_enum_fwd(t)) {
        char *s = em_type_suffix(t);
        out = xmalloc(strlen(s) + 20);
        sprintf(out, "ro_fmt_Enum_%s", s);
        free(s);
        return out;
    }
    {
        char *s = em_type_suffix(t);
        out = xmalloc(strlen(s) + 20);
        sprintf(out, "ro_fmt_Class_%s", s);
        free(s);
    }
    return out;
}

/* Emit the argument for formatting one element: arrays/classes are
 * pointers (pass the value); everything else is passed by address. */
static int em_elem_is_pointer(const char *t) {
    return t && (em_is_array_type(t) || em_is_fn_type(t) ||
                 strcmp(t, "response") == 0 ||
                 find_class(t) != NULL || find_enum_fwd(t) != NULL);
}

/* Emit a formatter prototype into the fmt stream (once). */
static void em_fmt_prototype(const char *t) {
    char *fname = em_elem_fmt_name(t);
    if (em_struct_seen(fname)) { free(fname); return; }
    em_struct_mark(fname);
    FILE *prev = em_switch(g_em->f_fmt);
    if (em_is_array_type(t)) {
        char *s = em_array_struct_name(t);
        fprintf(g_em->out, "static void %s(StrBuf *sb, const struct %s *a);\n", fname, s);
    } else if (em_is_result_type(t)) {
        char *s = em_result_struct_name(t);
        fprintf(g_em->out, "static void %s(StrBuf *sb, const struct %s *r);\n", fname, s);
    } else if (em_is_fn_type(t)) {
        char *s = em_closure_struct_name(t);
        fprintf(g_em->out, "static void %s(StrBuf *sb, const struct %s *c);\n", fname, s);
        free(s);
    } else if (find_enum_fwd(t)) {
        fprintf(g_em->out, "static void %s(StrBuf *sb, const struct %s *e);\n", fname, em_enum_cname(t));
    } else if (find_class(t)) {
        fprintf(g_em->out, "static void %s(StrBuf *sb, const struct %s *o);\n", fname, em_class_cname(t));
    }
    g_em->out = prev;
    free(fname);
}

static void em_emit_formatter_for(const char *t) {
    /* Prototypes for everything this formatter references, first. */
    em_fmt_prototype(t);
    if (em_is_array_type(t)) {
        char *inner = ct_inner_type(t);
        em_fmt_prototype(inner);
        free(inner);
    } else if (em_is_result_type(t)) {
        char *vt = NULL, *ek = NULL;
        if (result_type_parts(t, &vt, &ek)) { em_fmt_prototype(vt); free(vt); free(ek); }
    } else {
        ClassDef *cd = find_class(t);
        if (cd) for (int i = 0; i < cd->field_count; i++)
            em_fmt_prototype(cd->fields[i].decl_type);
    }
    FILE *prev = em_switch(g_em->f_fmt);
    if (em_is_array_type(t)) {
        char *sname = em_array_struct_name(t);
        char *inner = ct_inner_type(t);
        char *ef = em_elem_fmt_name(inner);
        fprintf(g_em->out,
            "static void ro_fmt_%s(StrBuf *sb, const struct %s *a) {\n"
            "    sb_putc(sb, '[');\n"
            "    if (a) for (int64_t i = 0; i < a->count; i++) {\n"
            "        if (i) sb_puts(sb, \", \");\n",
            sname, sname);
        if (em_elem_is_pointer(inner))
            fprintf(g_em->out, "        %s(sb, a->elems[i]);\n", ef);
        else
            fprintf(g_em->out, "        %s(sb, &a->elems[i]);\n", ef);
        fputs("    }\n    sb_putc(sb, ']');\n}\n", g_em->out);
        fprintf(g_em->out,
            "static RoVal ro_box_%s(struct %s *a) {\n"
            "    RoVal v; v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"%s\"; v.ptr = a; v.fmt = (void (*)(StrBuf *, const void *))ro_fmt_%s;\n"
            "    return v;\n}\n",
            sname, sname, t, sname);
    } else if (em_is_result_type(t)) {
        char *sname = em_result_struct_name(t);
        char *vt = NULL, *ek = NULL;
        result_type_parts(t, &vt, &ek);
        char *ef = em_elem_fmt_name(vt);
        fprintf(g_em->out,
            "static void ro_fmt_%s(StrBuf *sb, const struct %s *r) {\n"
            "    if (!r || !r->ok) {\n"
            "        sb_puts(sb, \"error[\");\n"
            "        sb_puts(sb, (r && r->kind) ? r->kind : \"unknown\");\n"
            "        sb_puts(sb, \"]: \");\n"
            "        sb_puts(sb, (r && r->message) ? r->message : \"error\");\n"
            "        return;\n"
            "    }\n",
            sname, sname);
        if (em_elem_is_pointer(vt))
            fprintf(g_em->out, "    %s(sb, r->val);\n", ef);
        else if (vt && strcmp(vt, "void") == 0)
            fputs("    /* void payload */\n", g_em->out);
        else
            fprintf(g_em->out, "    %s(sb, &r->val);\n", ef);
        fputs("}\n", g_em->out);
        fprintf(g_em->out,
            "static RoVal ro_box_%s(struct %s r) {\n"
            "    struct %s *c = xmalloc(sizeof *c); *c = r;\n"
            "    RoVal v; v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"%s\"; v.ptr = c; v.fmt = (void (*)(StrBuf *, const void *))ro_fmt_%s;\n"
            "    return v;\n}\n",
            sname, sname, sname, t, sname);
    } else if (em_is_fn_type(t)) {
        char *sname = em_closure_struct_name(t);
        fprintf(g_em->out,
            "static void ro_fmt_%s(StrBuf *sb, const struct %s *c) {\n"
            "    (void)c; sb_puts(sb, \"<closure>\");\n}\n",
            sname, sname);
        fprintf(g_em->out,
            "static RoVal ro_box_%s(struct %s *c) {\n"
            "    RoVal v; v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"%s\"; v.ptr = c; v.fmt = (void (*)(StrBuf *, const void *))ro_fmt_%s;\n"
            "    return v;\n}\n",
            sname, sname, t, sname);
        free(sname);
    } else if (find_enum_fwd(t)) {
        EnumDef *ed = find_enum_fwd(t);
        char *esuf = em_type_suffix(t);
        char *ecn = em_enum_cname(t);
        /* prototypes for payload formatters first */
        for (int v = 0; v < ed->variant_count; v++)
            for (int i = 0; i < ed->variants[v].payload_count; i++)
                em_fmt_prototype(ed->variants[v].payload_types[i]);
        fprintf(g_em->out,
            "static void ro_fmt_Enum_%s(StrBuf *sb, const struct %s *e) {\n"
            "    if (!e) { sb_puts(sb, \"%s::?\"); return; }\n"
            "    sb_puts(sb, \"%s::\");\n"
            "    switch ((int)e->variant) {\n",
            esuf, ecn, t, t);
        for (int v = 0; v < ed->variant_count; v++) {
            fprintf(g_em->out, "        case %d: sb_puts(sb, \"%s\");", v, ed->variants[v].name);
            if (ed->variants[v].payload_count > 0) {
                fputs(" sb_putc(sb, '(');\n", g_em->out);
                for (int i = 0; i < ed->variants[v].payload_count; i++) {
                    const char *pt = ed->variants[v].payload_types[i];
                    char *ef = em_elem_fmt_name(pt);
                    if (i) fprintf(g_em->out, "            sb_puts(sb, \", \");\n");
                    if (em_elem_is_pointer(pt))
                        fprintf(g_em->out, "            %s(sb, e->u.v%d.p%d);\n", ef, v, i);
                    else
                        fprintf(g_em->out, "            %s(sb, &e->u.v%d.p%d);\n", ef, v, i);
                    free(ef);
                }
                fputs("            sb_putc(sb, ')');\n", g_em->out);
            }
            fputs(" break;\n", g_em->out);
        }
        fputs("        default: sb_puts(sb, \"?\"); break;\n    }\n}\n", g_em->out);
        fprintf(g_em->out,
            "static RoVal ro_box_Enum_%s(struct %s *e) {\n"
            "    RoVal v; v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"%s\"; v.ptr = e; v.fmt = (void (*)(StrBuf *, const void *))ro_fmt_Enum_%s;\n"
            "    return v;\n}\n",
            esuf, ecn, t, esuf);
        free(esuf);
        free(ecn);
    } else if (find_class(t)) {
        ClassDef *cd = find_class(t);
        char *csuf = em_type_suffix(t);
        char *ccn = em_class_cname(t);
        fprintf(g_em->out,
            "static void ro_fmt_Class_%s(StrBuf *sb, const struct %s *o) {\n"
            "    sb_puts(sb, \"%s{\");\n",
            csuf, ccn, cd->name);
        FieldDef **fmt_all = NULL;
        int fmt_n = class_all_fields(cd, &fmt_all);
        for (int i = 0; i < fmt_n; i++) {
            FieldDef *fd = fmt_all[i];
            char *ef = em_elem_fmt_name(fd->decl_type);
            fprintf(g_em->out, "    if (%d) sb_puts(sb, \", \");\n", i);
            fprintf(g_em->out, "    sb_puts(sb, \"%s: \");\n", fd->name);
            if (em_elem_is_pointer(fd->decl_type))
                fprintf(g_em->out, "    %s(sb, o ? o->f_%s : NULL);\n", ef, fd->name);
            else
                fprintf(g_em->out, "    if (o) %s(sb, &o->f_%s);\n", ef, fd->name);
        }
        free(fmt_all);
        fputs("    sb_putc(sb, '}');\n}\n", g_em->out);
        fprintf(g_em->out,
            "static RoVal ro_box_Class_%s(struct %s *o) {\n"
            "    RoVal v; v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"%s\"; v.ptr = o; v.fmt = (void (*)(StrBuf *, const void *))ro_fmt_Class_%s;\n"
            "    return v;\n}\n",
            csuf, ccn, cd->name, csuf);
        free(csuf);
        free(ccn);
    }
    g_em->out = prev;
}

/* Emit ro_release_<type> for an array/class type into the types stream.
 * Storage model: array/class fields holding reference types store the
 * pointer itself, so release passes the pointer (not its address);
 * string fields are freed directly; Result fields release payload. */
static char *em_release_name_for(const char *t);

static void em_emit_release_for(const char *t) {
    if (!t) return;
    if (em_is_array_type(t)) {
        char *sname = em_array_struct_name(t);
        char name[1024];
        snprintf(name, sizeof name, "ro_release_%s", sname);
        if (em_struct_seen(name)) return;
        em_struct_mark(name);
        char *inner = ct_inner_type(t);
        em_emit_struct_for(inner);
        FILE *prev = em_switch(g_em->f_types);
        fprintf(g_em->out, "static void %s(struct %s *a) {\n"
                           "    if (!a || --a->refcount > 0) return;\n", name, sname);
        if (inner && strcmp(inner, "string") == 0)
            fprintf(g_em->out, "    for (int64_t i = 0; i < a->count; i++) ro_release_str(a->elems[i]);\n");
        else if (em_elem_is_pointer(inner))
            fprintf(g_em->out, "    for (int64_t i = 0; i < a->count; i++) %s(a->elems[i]);\n",
                    em_release_name_for(inner));
        else if (em_is_result_type(inner))
            fprintf(g_em->out, "    for (int64_t i = 0; i < a->count; i++) %s(&a->elems[i]);\n",
                    em_release_name_for(inner));
        fprintf(g_em->out, "    free(a->elems); free(a);\n}\n");
        g_em->out = prev;
        free(inner);
        return;
    }
    ClassDef *cd = find_class(t);
    if (cd) {
        char name[1024];
        char *tsuf = em_type_suffix(t);
        snprintf(name, sizeof name, "ro_release_Class_%s", tsuf);
        free(tsuf);
        if (em_struct_seen(name)) return;
        em_struct_mark(name);
        em_emit_struct_for(t);
        FILE *prev = em_switch(g_em->f_types);
        fprintf(g_em->out, "static void %s(struct %s *o) {\n"
                           "    if (!o || --o->refcount > 0) return;\n", name, em_class_cname(t));
        FieldDef **rel_all = NULL;
        int rel_n = class_all_fields(cd, &rel_all);
        for (int i = 0; i < rel_n; i++) {
            const char *ft = rel_all[i]->decl_type;
            if (strcmp(ft, "string") == 0) {
                fprintf(g_em->out, "    ro_release_str(o->f_%s);\n", rel_all[i]->name);
            } else if (em_is_array_type(ft) || em_is_fn_type(ft) || find_class(ft) || find_enum_fwd(ft)) {
                char *rel = em_release_name_for(ft);
                fprintf(g_em->out, "    %s(o->f_%s);\n", rel, rel_all[i]->name);
                free(rel);
            } else if (em_is_result_type(ft)) {
                char *rel = em_release_name_for(ft);
                fprintf(g_em->out, "    %s(&o->f_%s);\n", rel, rel_all[i]->name);
                free(rel);
            }
        }
        free(rel_all);
        fprintf(g_em->out, "    free(o);\n}\n");
        g_em->out = prev;
        return;
    }
    EnumDef *ed = find_enum_fwd(t);
    if (ed) {
        char name[1024];
        char *tsuf = em_type_suffix(t);
        snprintf(name, sizeof name, "ro_release_Enum_%s", tsuf);
        free(tsuf);
        if (em_struct_seen(name)) return;
        em_struct_mark(name);
        em_emit_struct_for(t);
        FILE *prev = em_switch(g_em->f_types);
        fprintf(g_em->out, "static void %s(struct %s *e) {\n"
                           "    if (!e || --e->refcount > 0) return;\n"
                           "    switch ((int)e->variant) {\n", name, em_enum_cname(t));
        for (int v = 0; v < ed->variant_count; v++) {
            fprintf(g_em->out, "        case %d:\n", v);
            for (int i = 0; i < ed->variants[v].payload_count; i++) {
                const char *pt = ed->variants[v].payload_types[i];
                if (strcmp(pt, "string") == 0) {
                    fprintf(g_em->out, "            ro_release_str(e->u.v%d.p%d);\n", v, i);
                    continue;
                }
                if (em_is_array_type(pt) || em_is_fn_type(pt) || find_class(pt) || find_enum_fwd(pt)) {
                    char *rel = em_release_name_for(pt);
                    fprintf(g_em->out, "            %s(e->u.v%d.p%d);\n", rel, v, i);
                    free(rel);
                } else if (em_is_result_type(pt)) {
                    char *rel = em_release_name_for(pt);
                    fprintf(g_em->out, "            %s(&e->u.v%d.p%d);\n", rel, v, i);
                    free(rel);
                }
            }
            fputs("            break;\n", g_em->out);
        }
        fprintf(g_em->out, "        default: break;\n    }\n    free(e);\n}\n");
        g_em->out = prev;
    }
}

/* Retain/release helpers for an owned type's stored form:
 * arrays/classes/enums/closures store pointers (retain++ on the
 * pointer); Results are by-value structs whose payload is retained
 * via ro_retain_Res_*(&expr); strings are refcounted boxes retained
 * via ro_str_retain. NULL for scalars. */
static char *em_retain_call(const char *t, const char *expr) {
    char *out;
    if (!t) return NULL;
    if (strcmp(t, "string") == 0) {
        out = xmalloc(strlen(expr) + 32);
        sprintf(out, "ro_str_retain(%s)", expr);
        return out;
    }
    if (em_is_result_type(t)) {
        char *s = em_result_struct_name(t);
        out = xmalloc(strlen(s) + strlen(expr) + 16);
        sprintf(out, "ro_retain_%s(&(%s))", s, expr);
        free(s);
        return out;
    }
    if (strcmp(t, "map") == 0) {
        out = xmalloc(strlen(expr) * 2 + 48);
        sprintf(out, "if (%s) ((RoMap *)(%s))->refcount++", expr, expr);
        return out;
    }
    if (strcmp(t, "table") == 0) {
        out = xmalloc(strlen(expr) * 2 + 48);
        sprintf(out, "if (%s) ((RoData *)(%s))->refcount++", expr, expr);
        return out;
    }
    if (strcmp(t, "json") == 0 || strcmp(t, "hasher") == 0 || strcmp(t, "job") == 0 ||
        strcmp(t, "lock") == 0 || strcmp(t, "event") == 0 || strcmp(t, "semaphore") == 0 ||
        strcmp(t, "condition") == 0 || strcmp(t, "barrier") == 0 || strcmp(t, "queue") == 0 ||
        strcmp(t, "response") == 0) {
        const char *cast = strcmp(t, "response") == 0 ? "RoResponse" :
                           strcmp(t, "json") == 0 ? "RoJson" :
                           strcmp(t, "hasher") == 0 ? "RoHash" :
                           strcmp(t, "job") == 0 ? "RoJob" :
                           strcmp(t, "lock") == 0 ? "RoLock" :
                           strcmp(t, "event") == 0 ? "RoEvent" :
                           strcmp(t, "semaphore") == 0 ? "RoSem" :
                           strcmp(t, "condition") == 0 ? "RoCond" :
                           strcmp(t, "barrier") == 0 ? "RoBarrier" : "RoQueue";
        out = xmalloc(strlen(expr) * 2 + strlen(cast) + 32);
        sprintf(out, "if (%s) ((%s *)(%s))->refcount++", expr, cast, expr);
        return out;
    }
    if (em_is_array_type(t) || em_is_fn_type(t) || find_class(t) ||
        find_enum_fwd(t)) {
        out = xmalloc(strlen(expr) * 2 + 64);
        sprintf(out, "if (%s) (%s)->refcount++", expr, expr);
        return out;
    }
    return NULL;
}

static char *em_release_call(const char *t, const char *expr) {
    char *rel = NULL;
    char *out;
    if (!t) return NULL;
    if (strcmp(t, "string") == 0) {
        out = xmalloc(strlen(expr) + 32);
        sprintf(out, "ro_release_str(%s)", expr);
        return out;
    }
    if (em_is_result_type(t)) {
        rel = em_release_name_for(t);
        out = xmalloc(strlen(rel) + strlen(expr) + 8);
        sprintf(out, "%s(&(%s))", rel, expr);
        free(rel);
        return out;
    }
    if (em_is_array_type(t) || em_is_fn_type(t) || find_class(t) ||
        find_enum_fwd(t) || strcmp(t, "hasher") == 0 || strcmp(t, "json") == 0 ||
        strcmp(t, "map") == 0 || strcmp(t, "response") == 0 || strcmp(t, "table") == 0 ||
        strcmp(t, "job") == 0 || strcmp(t, "lock") == 0 || strcmp(t, "event") == 0 ||
        strcmp(t, "semaphore") == 0 || strcmp(t, "condition") == 0 ||
        strcmp(t, "barrier") == 0 || strcmp(t, "queue") == 0 || strcmp(t, "shared") == 0) {
        rel = em_release_name_for(t);
        out = xmalloc(strlen(rel) + strlen(expr) + 32);
        sprintf(out, "%s((void *)(%s))", rel, expr);
        free(rel);
        return out;
    }
    return NULL;
}

/* Release call for owned entry i (generic closures release via
 * their per-origin GenCl release function). */
static char *em_owned_release_call(int i) {
    if (g_em->owned_gen && g_em->owned_gen[i]) {
        const char *o = g_em->owned_gen[i];
        const char *n = g_em->owned[i];
        char *out = xmalloc(strlen(o) + strlen(n) + 32);
        sprintf(out, "ro_release_GenCl_%s(%s)", o, n);
        return out;
    }
    return em_release_call(g_em->owned_types[i], g_em->owned[i]);
}

/* The release-function name for a value type (pointer-taking for
 * reference types; takes the address of the stored value). */
static char *em_release_name_for(const char *t) {
    char *out;
    if (!t) return xstrdup("ro_release_void");
    if (strcmp(t, "string") == 0 || strcmp(t, "code") == 0) return xstrdup("ro_release_str");
    if (strcmp(t, "hasher") == 0) return xstrdup("ro_hash_release");
    if (strcmp(t, "json") == 0) return xstrdup("ro_json_release");
    if (strcmp(t, "map") == 0) return xstrdup("ro_map_release");
    if (strcmp(t, "table") == 0) return xstrdup("ro_data_release");
    if (strcmp(t, "response") == 0) return xstrdup("ro_resp_release");
    if (strcmp(t, "job") == 0) return xstrdup("ro_job_release");
    if (strcmp(t, "lock") == 0) return xstrdup("ro_lock_release");
    if (strcmp(t, "event") == 0) return xstrdup("ro_event_release");
    if (strcmp(t, "semaphore") == 0) return xstrdup("ro_sem_release");
    if (strcmp(t, "condition") == 0) return xstrdup("ro_cond_release");
    if (strcmp(t, "barrier") == 0) return xstrdup("ro_barrier_release");
    if (strcmp(t, "queue") == 0) return xstrdup("ro_queue_release");
    if (strcmp(t, "shared") == 0) return xstrdup("ro_shared_release");
    if (em_is_fn_type(t)) {
        char *s = em_closure_struct_name(t);
        out = xmalloc(strlen(s) + 14);
        sprintf(out, "ro_release_%s", s);
        free(s);
        return out;
    }
    if (em_is_array_type(t)) {
        char *s = em_array_struct_name(t);
        out = xmalloc(strlen(s) + 14);
        sprintf(out, "ro_release_%s", s);
        return out;
    }
    if (em_is_result_type(t)) {
        char *s = em_result_struct_name(t);
        out = xmalloc(strlen(s) + 14);
        sprintf(out, "ro_release_%s", s);
        return out;
    }
    if (find_class(t)) {
        char *s = em_type_suffix(t);
        out = xmalloc(strlen(s) + 20);
        sprintf(out, "ro_release_Class_%s", s);
        free(s);
        return out;
    }
    if (find_enum_fwd(t)) {
        char *s = em_type_suffix(t);
        out = xmalloc(strlen(s) + 20);
        sprintf(out, "ro_release_Enum_%s", s);
        free(s);
        return out;
    }
    return xstrdup("ro_release_void");
}

static void em_emit_struct_for(const char *t) {
    if (!t || strcmp(t, "unknown") == 0 || strcmp(t, "void") == 0) return;
    if (em_is_array_type(t)) {
        char *sname = em_array_struct_name(t);
        if (em_struct_seen(sname)) return;
        /* Emit the typedef BEFORE recursing (only needs forward decls
         * of the element type), then mark, then recurse — this keeps
         * self-referential [Node] ordering correct. */
        char *inner = ct_inner_type(t);
        FILE *prev = em_switch(g_em->f_types);
        fprintf(g_em->out, "typedef struct %s { %s *elems; int64_t count, cap; int64_t refcount; } %s;\n"
                           "static void ro_release_%s(struct %s *a);\n",
                sname, em_ctype(inner), sname, sname, sname);
        if (strcmp(sname, "Arr_string") == 0) {
            fputs("static struct Arr_string *ro_str_split(const char *s, int64_t sep) {\n"
                  "    struct Arr_string *a = xmalloc(sizeof *a); a->count = 0; a->cap = 8; a->refcount = 1;\n"
                  "    a->elems = xmalloc(sizeof(char *) * 8);\n"
                  "    const char *start = s; const char *p = s;\n"
                  "    for (;;) {\n"
                  "        if (*p == '\\0') {\n"
                  "            if (a->count >= a->cap) { a->cap *= 2; a->elems = xrealloc(a->elems, (size_t)a->cap * sizeof(char *)); }\n"
                  "            { RoStrHdr *hdr = xmalloc(sizeof(RoStrHdr) + (size_t)(p - start) + 1); hdr->refcount = 1; hdr->len = (int64_t)(p - start); hdr->cap = (int64_t)(p - start); hdr->cplen = -1; memcpy(hdr->data, start, (size_t)(p - start)); hdr->data[p - start] = 0; a->elems[a->count++] = hdr->data; }\n"
                  "            break;\n"
                  "        }\n"
                  "        size_t adv; int64_t cp = ro_utf8_decode(p, &adv);\n"
                  "        if (cp == sep) {\n"
                  "            if (a->count >= a->cap) { a->cap *= 2; a->elems = xrealloc(a->elems, (size_t)a->cap * sizeof(char *)); }\n"
                  "            { RoStrHdr *hdr = xmalloc(sizeof(RoStrHdr) + (size_t)(p - start) + 1); hdr->refcount = 1; hdr->len = (int64_t)(p - start); hdr->cap = (int64_t)(p - start); hdr->cplen = -1; memcpy(hdr->data, start, (size_t)(p - start)); hdr->data[p - start] = 0; a->elems[a->count++] = hdr->data; }\n"
                  "            p += adv; start = p;\n"
                  "        } else p += adv;\n"
                  "    }\n"
                  "    return a;\n"
                  "}\n", g_em->out);
        }
        fputc('\n', g_em->out);
        g_em->out = prev;
        em_struct_mark(sname);
        em_emit_struct_for(inner);
        em_emit_formatter_for(t);
        em_emit_release_for(t);
        free(inner);
        return;
    }
    if (em_is_result_type(t)) {
        char *sname = em_result_struct_name(t);
        if (em_struct_seen(sname)) return;
        em_struct_mark(sname);
        char *vt = NULL, *ek = NULL;
        result_type_parts(t, &vt, &ek);
        em_emit_struct_for(vt);
        const char *pc = em_ctype(vt);
        if (strcmp(pc, "void") == 0) pc = "int64_t";
        FILE *prev = em_switch(g_em->f_types);
        fprintf(g_em->out,
            "typedef struct %s { int ok; const char *kind; char *message; %s val; } %s;\n\n",
            sname, pc, sname);
        g_em->out = prev;
        em_emit_formatter_for(t);
        /* Result payload release (by address; value semantics). */
        {
            char rname[1024];
            snprintf(rname, sizeof rname, "ro_release_%s", sname);
            if (!em_struct_seen(rname)) {
                em_struct_mark(rname);
                FILE *p2 = em_switch(g_em->f_types);
                fprintf(g_em->out, "static void %s(struct %s *r) {\n"
                                   "    if (!r) return;\n"
                                   "    if (!r->ok) { ro_release_str(r->message); return; }\n",
                        rname, sname);
                if (vt && strcmp(vt, "string") == 0)
                    fputs("    ro_release_str(r->val);\n", g_em->out);
                else if (vt && (em_is_array_type(vt) || em_is_fn_type(vt) || find_class(vt) ||
                                find_enum_fwd(vt)))
                    fprintf(g_em->out, "    %s(r->val);\n", em_release_name_for(vt));
                else if (vt && em_is_result_type(vt))
                    fprintf(g_em->out, "    %s(&r->val);\n", em_release_name_for(vt));
                fputs("}\n", g_em->out);
                g_em->out = p2;
            }
        }
        /* Result payload retain (by address; value semantics). */
        {
            char rname[1024];
            snprintf(rname, sizeof rname, "ro_retain_%s", sname);
            if (!em_struct_seen(rname)) {
                em_struct_mark(rname);
                FILE *p2 = em_switch(g_em->f_types);
                fprintf(g_em->out, "static void %s(struct %s *r) {\n"
                                   "    if (!r) return;\n"
                                   "    if (!r->ok) { ro_str_retain(r->message); return; }\n",
                        rname, sname);
                if (vt && strcmp(vt, "string") == 0)
                    fputs("    ro_str_retain(r->val);\n", g_em->out);
                else if (vt && (em_is_array_type(vt) || em_is_fn_type(vt) || find_class(vt) ||
                           find_enum_fwd(vt)))
                    fputs("    if (r->val) r->val->refcount++;\n", g_em->out);
                else if (vt && em_is_result_type(vt)) {
                    char *ns = em_result_struct_name(vt);
                    fprintf(g_em->out, "    ro_retain_%s(&r->val);\n", ns);
                    free(ns);
                }
                fputs("}\n", g_em->out);
                g_em->out = p2;
            }
        }
        /* Structural equality (for enum payloads; top-level Result
         * == is rejected by the checker in both engines). */
        {
            char rname[1024];
            snprintf(rname, sizeof rname, "ro_res_eq_%s", sname);
            if (!em_struct_seen(rname)) {
                em_struct_mark(rname);
                FILE *p2 = em_switch(g_em->f_types);
                fprintf(g_em->out, "static int %s(const struct %s *a, const struct %s *b) {\n"
                                   "    if (a == b) return 1;\n"
                                   "    if (!a || !b || a->ok != b->ok) return 0;\n"
                                   "    if (!a->ok) return strcmp(a->kind ? a->kind : \"\", b->kind ? b->kind : \"\") == 0 && strcmp(a->message ? a->message : \"\", b->message ? b->message : \"\") == 0;\n",
                        rname, sname, sname);
                if (vt && strcmp(vt, "string") == 0)
                    fputs("    return strcmp(a->val ? a->val : \"\", b->val ? b->val : \"\") == 0;\n", g_em->out);
                else if (vt && em_is_result_type(vt)) {
                    char *ns = em_result_struct_name(vt);
                    fprintf(g_em->out, "    return ro_res_eq_%s(&a->val, &b->val);\n", ns);
                    free(ns);
                } else
                    fputs("    return a->val == b->val;\n", g_em->out);
                fputs("}\n", g_em->out);
                g_em->out = p2;
            }
        }
        return;
    }
    if (em_is_fn_type(t)) {
        char *sname = em_closure_struct_name(t);
        if (em_struct_seen(sname)) return;
        em_struct_mark(sname);   /* before recursing: self-referential sigs */
        char **pts = NULL;
        int npt = 0;
        char *ret = NULL;
        em_fn_sig_parse(t, &pts, &npt, &ret);
        for (int i = 0; i < npt; i++) em_emit_struct_for(pts[i]);
        em_emit_struct_for(ret);
        FILE *prev = em_switch(g_em->f_types);
        fprintf(g_em->out, "typedef struct %s {\n    int64_t refcount;\n    void *env;\n    void (*release_env)(void *);\n    %s (*call)(void *",
                sname, em_ctype(ret));
        for (int i = 0; i < npt; i++)
            fprintf(g_em->out, ", %s", em_ctype(pts[i]));
        fputs(");\n", g_em->out);
        fprintf(g_em->out, "} %s;\n", sname);
        fprintf(g_em->out, "static void ro_release_%s(struct %s *c);\n\n", sname, sname);
        g_em->out = prev;
        /* release definition (once) */
        {
            char rname[1024];
            snprintf(rname, sizeof rname, "ro_release_%s", sname);
            if (!em_struct_seen(rname)) {
                em_struct_mark(rname);
                FILE *p2 = em_switch(g_em->f_types);
                fprintf(g_em->out, "static void %s(struct %s *c) {\n"
                                   "    if (!c || --c->refcount > 0) return;\n"
                                   "    if (c->release_env) c->release_env(c->env);\n"
                                   "    free(c);\n}\n\n", rname, sname);
                g_em->out = p2;
            }
        }
        em_emit_formatter_for(t);
        for (int i = 0; i < npt; i++) free(pts[i]);
        free(pts);
        free(ret);
        free(sname);
        return;
    }
    ClassDef *cd = find_class(t);
    if (cd && !classdef_is_template(cd)) {
        char name[600];
        char *ccn = em_class_cname(t);
        snprintf(name, sizeof name, "%s", ccn);
        if (em_struct_seen(name)) { free(ccn); return; }
        /* Typedef first (field types are pointer spellings needing
         * only forward declarations), then mark, then recurse into
         * field types for their formatters/releases. */
        /* Flattened fields (ancestors first) + runtime class tag. */
        FieldDef **allf = NULL;
        int nallf = class_all_fields(cd, &allf);
        FILE *prev = em_switch(g_em->f_types);
        fprintf(g_em->out, "typedef struct %s {\n    int64_t refcount;\n    const char *klass;\n", ccn);
        for (int i = 0; i < nallf; i++)
            fprintf(g_em->out, "    %s f_%s;\n", em_ctype(allf[i]->decl_type),
                    allf[i]->name);
        fprintf(g_em->out, "} %s;\n\n", ccn);
        free(ccn);
        free(allf);
        g_em->out = prev;
        em_struct_mark(name);
        {
            FieldDef **allf2 = NULL;
            int nallf2 = class_all_fields(cd, &allf2);
            for (int i = 0; i < nallf2; i++)
                em_emit_struct_for(allf2[i]->decl_type);
            free(allf2);
        }
        em_emit_formatter_for(t);
        em_emit_release_for(t);
        em_ensure_class_protos(cd);
        return;
    }
    EnumDef *ed = find_enum_fwd(t);
    if (ed && ed->type_param_count == 0) {
        char name[600];
        char *ecn = em_enum_cname(t);
        snprintf(name, sizeof name, "%s", ecn);
        if (em_struct_seen(name)) { free(ecn); return; }
        /* Payload storage: a union over per-variant structs (vN_pM),
         * so each variant's slots keep their own types even when
         * variants share slot indices with different types. */
        int maxp = 0;
        for (int v = 0; v < ed->variant_count; v++)
            if (ed->variants[v].payload_count > maxp) maxp = ed->variants[v].payload_count;
        /* By-value Result payloads need their struct defined before
         * the typedef below; mark first so self-referential payloads
         * (Result[E, ...]) terminate. */
        em_struct_mark(name);
        for (int v = 0; v < ed->variant_count; v++)
            for (int i = 0; i < ed->variants[v].payload_count; i++)
                if (em_is_result_type(ed->variants[v].payload_types[i]))
                    em_emit_struct_for(ed->variants[v].payload_types[i]);
        FILE *prev = em_switch(g_em->f_types);
        fprintf(g_em->out, "typedef struct %s {\n    int64_t refcount;\n    int64_t variant;\n    union {\n", ecn);
        for (int v = 0; v < ed->variant_count; v++) {
            if (ed->variants[v].payload_count == 0) continue;
            fprintf(g_em->out, "        struct { ");
            for (int i = 0; i < ed->variants[v].payload_count; i++)
                fprintf(g_em->out, "%s p%d; ", em_ctype(ed->variants[v].payload_types[i]), i);
            fprintf(g_em->out, "} v%d;\n", v);
        }
        if (maxp == 0) fprintf(g_em->out, "        int64_t _pad;\n");
        fprintf(g_em->out, "    } u;\n} %s;\n\n", ecn);
        free(ecn);
        /* Structural equality helper (payloads compared per variant). */
        for (int v = 0; v < ed->variant_count; v++)
            for (int i = 0; i < ed->variants[v].payload_count; i++) {
                const char *pt = ed->variants[v].payload_types[i];
                if (em_is_result_type(pt)) {
                    char *sn = em_result_struct_name(pt);
                    fprintf(g_em->out, "static int ro_res_eq_%s(const struct %s *, const struct %s *);\n",
                            sn, sn, sn);
                    free(sn);
                }
            }
        {
            char *esuf = em_type_suffix(t);
            fprintf(g_em->out, "static int ro_enum_eq_%s(const struct %s *a, const struct %s *b) {\n",
                    esuf, em_enum_cname(t), em_enum_cname(t));
            free(esuf);
        }
        fprintf(g_em->out, "    if (a == b) return 1;\n    if (!a || !b || a->variant != b->variant) return 0;\n    switch ((int)a->variant) {\n");
        for (int v = 0; v < ed->variant_count; v++) {
            fprintf(g_em->out, "        case %d: return ", v);
            if (ed->variants[v].payload_count == 0) {
                fputs("1;\n", g_em->out);
            } else {
                for (int i = 0; i < ed->variants[v].payload_count; i++) {
                    const char *pt = ed->variants[v].payload_types[i];
                    if (i) fputs(" && ", g_em->out);
                    if (strcmp(pt, "string") == 0)
                        fprintf(g_em->out, "strcmp(a->u.v%d.p%d, b->u.v%d.p%d) == 0", v, i, v, i);
                    else if (em_is_result_type(pt)) {
                        char *sn = em_result_struct_name(pt);
                        fprintf(g_em->out, "ro_res_eq_%s(&a->u.v%d.p%d, &b->u.v%d.p%d)", sn, v, i, v, i);
                        free(sn);
                    }
                    else
                        fprintf(g_em->out, "a->u.v%d.p%d == b->u.v%d.p%d", v, i, v, i);
                }
                fputs(";\n", g_em->out);
            }
        }
        fputs("        default: return 0;\n    }\n}\n", g_em->out);
        g_em->out = prev;
        em_struct_mark(name);
        for (int v = 0; v < ed->variant_count; v++)
            for (int i = 0; i < ed->variants[v].payload_count; i++)
                em_emit_struct_for(ed->variants[v].payload_types[i]);
        em_emit_formatter_for(t);
        em_emit_release_for(t);
    }
}

/* ------------------------------------------------------------------ */
/* Variable-type environment                                           */
/* ------------------------------------------------------------------ */

static void em_var_push_scope(void) {
    if (g_em->var_mark_depth < 128) {
        g_em->var_mark[g_em->var_mark_depth] = g_em->var_count;
        g_em->owned_marks[g_em->var_mark_depth] = g_em->owned_count;
        g_em->var_mark_depth++;
    }
}

static void em_var_pop_scope(void) {
    int had_mark = g_em->var_mark_depth > 0;
    int mark = had_mark ? g_em->var_mark[--g_em->var_mark_depth] : 0;
    int omark = had_mark ? g_em->owned_marks[g_em->var_mark_depth]
                         : g_em->owned_count;
    for (int i = mark; i < g_em->var_count; i++) {
        free(g_em->vars[i].name);
        free(g_em->vars[i].type);
        free(g_em->vars[i].gen_origin);
        free(g_em->vars[i].job_ret);
    }
    g_em->var_count = mark;
    for (int i = omark; i < g_em->owned_count; i++) {
        free(g_em->owned[i]);
        free(g_em->owned_types[i]);
        if (g_em->owned_gen) free(g_em->owned_gen[i]);
    }
    if (omark <= g_em->owned_count) g_em->owned_count = omark;
}

static int em_is_ref_type(const char *t) {
    return t && (em_is_array_type(t) || em_is_fn_type(t) || find_class(t) != NULL ||
                 find_enum_fwd(t) != NULL || strcmp(t, "hasher") == 0 ||
                 strcmp(t, "json") == 0 || strcmp(t, "map") == 0 || strcmp(t, "response") == 0 || strcmp(t, "job") == 0 ||
                 strcmp(t, "lock") == 0 || strcmp(t, "event") == 0 ||
                 strcmp(t, "semaphore") == 0 || strcmp(t, "condition") == 0 ||
                 strcmp(t, "barrier") == 0 || strcmp(t, "queue") == 0);
}

/* Owned at scope exit: pointer-ref types, by-value Results
 * (whose payloads are retained/released via ro_retain/release),
 * and strings (refcounted boxes). */
static int em_is_owned_type(const char *t) {
    return em_is_ref_type(t) || em_is_result_type(t) ||
           (t && (strcmp(t, "string") == 0 || strcmp(t, "code") == 0 || strcmp(t, "hasher") == 0 || strcmp(t, "json") == 0));
}

/* Generic fn type (mentions a bare type-parameter name)? */
static int em_type_is_generic_fn(const char *t) {
    char **pts = NULL;
    int npt = 0;
    char *ret = NULL;
    if (!em_fn_sig_parse(t, &pts, &npt, &ret)) return 0;
    int r = 0;
    const char *parts[64];
    int np = 0;
    for (int i = 0; i < npt && np < 64; i++) parts[np++] = pts[i];
    if (np < 64) parts[np++] = ret;
    for (int i = 0; i < np && !r; i++) {
        const char *p = parts[i];
        if (!p || !(p[0] >= 'A' && p[0] <= 'Z')) continue;
        int ident = 1;
        for (const char *q = p; *q; q++)
            if (!((*q >= 'A' && *q <= 'Z') || (*q >= 'a' && *q <= 'z') ||
                  (*q >= '0' && *q <= '9') || *q == '_')) ident = 0;
        if (ident && !find_class(p) && !find_enum_fwd(p)) r = 1;
    }
    if (pts) { for (int i = 0; i < npt; i++) free(pts[i]); free(pts); }
    free(ret);
    return r;
}

static void em_owned_add_internal(const char *cname, const char *type,
                                  int force, const char *gen_origin) {
    /* All scopes register: function-top locals are released at
     * __cleanup, nested-block locals at their block's end (em_block).
     * Params/self/captures are forced (function-scope by construction).
     * (break/continue/return paths that jump past a block end simply
     * leak that block's locals — never a double release.) */
    (void)force;
    if (!em_is_owned_type(type)) return;
    /* Same-scope re-lets (the map_string ritual) register the same C
     * slot twice otherwise, and cleanup would release it twice. */
    if (!force) {
        int floor = g_em->var_mark_depth > 0 ? g_em->owned_marks[g_em->var_mark_depth - 1] : 0;
        for (int i = floor; i < g_em->owned_count; i++)
            if (!strcmp(g_em->owned[i], cname)) return;
    }
    if (g_em->owned_count >= g_em->owned_cap) {
        g_em->owned_cap = g_em->owned_cap ? g_em->owned_cap * 2 : 32;
        g_em->owned = xrealloc(g_em->owned, (size_t)g_em->owned_cap * sizeof(char *));
        g_em->owned_types = xrealloc(g_em->owned_types, (size_t)g_em->owned_cap * sizeof(char *));
        g_em->owned_gen = xrealloc(g_em->owned_gen, (size_t)g_em->owned_cap * sizeof(char *));
    }
    g_em->owned[g_em->owned_count] = xstrdup(cname);
    g_em->owned_types[g_em->owned_count] = xstrdup(type);
    g_em->owned_gen[g_em->owned_count] = gen_origin ? xstrdup(gen_origin) : NULL;
    g_em->owned_count++;
}

static void em_owned_add_force(const char *cname, const char *type, int force) {
    em_owned_add_internal(cname, type, force, NULL);
}

static void em_owned_add_gen(const char *cname, const char *type, const char *gen_origin) {
    em_owned_add_internal(cname, type, 0, gen_origin);
}

static void em_owned_add(const char *cname, const char *type) {
    em_owned_add_force(cname, type, 0);
}

static void em_var_declare_mut(const char *name, const char *type, int is_mutable) {
    int floor = g_em->var_mark_depth > 0 ? g_em->var_mark[g_em->var_mark_depth - 1] : 0;
    for (int i = g_em->var_count - 1; i >= floor; i--) {
        if (strcmp(g_em->vars[i].name, name) == 0) {
            free(g_em->vars[i].type);
            g_em->vars[i].type = xstrdup(type ? type : "unknown");
            g_em->vars[i].is_mutable = is_mutable;
            free(g_em->vars[i].gen_origin);
            g_em->vars[i].gen_origin = NULL;
            g_em->vars[i].is_rowval = 0;
            free(g_em->vars[i].job_ret);
            g_em->vars[i].job_ret = NULL;
            g_em->vars[i].job_kind = -1;
            return;
        }
    }
    if (g_em->var_count >= g_em->var_cap) {
        g_em->var_cap = g_em->var_cap ? g_em->var_cap * 2 : 32;
        g_em->vars = xrealloc(g_em->vars, (size_t)g_em->var_cap * sizeof(*g_em->vars));
    }
    g_em->vars[g_em->var_count].name = xstrdup(name);
    g_em->vars[g_em->var_count].type = xstrdup(type ? type : "unknown");
    g_em->vars[g_em->var_count].is_mutable = is_mutable;
    g_em->vars[g_em->var_count].gen_origin = NULL;
    g_em->vars[g_em->var_count].is_rowval = 0;
    g_em->vars[g_em->var_count].job_ret = NULL;
    g_em->vars[g_em->var_count].job_kind = -1;
    g_em->var_count++;
}

/* SQL row variables: declared "unknown" but stored as RoVal locals. */
static void em_var_mark_rowval(const char *name) {
    for (int i = g_em->var_count - 1; i >= 0; i--)
        if (strcmp(g_em->vars[i].name, name) == 0) { g_em->vars[i].is_rowval = 1; return; }
}

static int em_var_is_rowval(const char *name) {
    for (int i = g_em->var_count - 1; i >= 0; i--)
        if (strcmp(g_em->vars[i].name, name) == 0) return g_em->vars[i].is_rowval;
    return 0;
}

static void em_var_mark_job(const char *name, const char *ret, int kind) {
    for (int i = g_em->var_count - 1; i >= 0; i--)
        if (strcmp(g_em->vars[i].name, name) == 0) {
            free(g_em->vars[i].job_ret);
            g_em->vars[i].job_ret = xstrdup(ret ? ret : "void");
            g_em->vars[i].job_kind = kind;
            return;
        }
}

static const char *em_var_job_ret(const char *name) {
    for (int i = g_em->var_count - 1; i >= 0; i--)
        if (strcmp(g_em->vars[i].name, name) == 0) return g_em->vars[i].job_ret;
    return NULL;
}

static int em_var_job_kind(const char *name) {
    for (int i = g_em->var_count - 1; i >= 0; i--)
        if (strcmp(g_em->vars[i].name, name) == 0) return g_em->vars[i].job_kind;
    return -1;
}

static const char *em_var_gen_origin(const char *name) {
    for (int i = g_em->var_count - 1; i >= 0; i--)
        if (strcmp(g_em->vars[i].name, name) == 0) return g_em->vars[i].gen_origin;
    return NULL;
}

static void em_var_set_gen_origin(const char *name, const char *origin) {
    for (int i = g_em->var_count - 1; i >= 0; i--) {
        if (strcmp(g_em->vars[i].name, name) == 0) {
            free(g_em->vars[i].gen_origin);
            g_em->vars[i].gen_origin = origin ? xstrdup(origin) : NULL;
            return;
        }
    }
}

static void em_var_declare(const char *name, const char *type) {
    em_var_declare_mut(name, type, 0);
}

static const char *em_var_type(const char *name) {
    for (int i = g_em->var_count - 1; i >= 0; i--)
        if (strcmp(g_em->vars[i].name, name) == 0) return g_em->vars[i].type;
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Lambda capture registry (B9)                                        */
/*                                                                     */
/* Capture-by-value snapshot: at each EX_CLOSURE site we record the   */
/* visible locals (innermost wins) and emit an env struct + release   */
/* into the types stream. Lambda *definitions* are deferred until     */
/* after all regular bodies and globals-init, so nested/global-init   */
/* lambdas are all registered before any definition is emitted.       */
/* ------------------------------------------------------------------ */

typedef struct {
    char *name;                 /* synthetic lambda name */
    char **cap_names;
    char **cap_types;
    char **cap_gen_origins;     /* GenCl origin per capture, or NULL */
    int *cap_is_cell;           /* mutable captures (B9 finish) */
    int *cap_is_mutable;
    int cap_count, cap_cap;
} EmLambdaInfo;

/* Generic closure boxes (B10+): type-erased env carriers dispatched
 * per-instantiation at call sites via ro_ginv_* thunks. */
static void em_emit_gencl_struct(const char *origin) {
    char key[600];
    snprintf(key, sizeof key, "GenCl_%s", origin);
    if (em_struct_seen(key)) return;
    em_struct_mark(key);
    FILE *prev = em_switch(g_em->f_types);
    fprintf(g_em->out,
            "typedef struct GenCl_%s { int64_t refcount; void *env; void (*release_env)(void *); } GenCl_%s;\n"
            "static void ro_release_GenCl_%s(struct GenCl_%s *c) { if (!c || --c->refcount > 0) return; c->release_env(c->env); free(c); }\n",
            origin, origin, origin, origin);
    g_em->out = prev;
}

static int g_globals_saved_count;   /* defined here; set by em_collect_globals */
static EmLambdaInfo *g_em_lambdas;
static int g_em_lambda_count, g_em_lambda_cap;

/* Hoisted owned locals for the function currently being emitted:
 * a top-level `let` of a reference type is pre-declared NULL at
 * function entry, so an early return (goto __cleanup) that jumps
 * over the let still releases a well-defined NULL. */
static char **g_em_hoisted;
static int g_em_hoisted_count, g_em_hoisted_cap;
static char **g_em_hoisted_done;
static int g_em_hoisted_done_count, g_em_hoisted_done_cap;

static int em_hoisted_has(char **list, int n, const char *name) {
    for (int i = 0; i < n; i++) if (strcmp(list[i], name) == 0) return 1;
    return 0;
}
static int g_em_cur_lambda_idx = -1;   /* >=0 while emitting a lambda body */

static EmLambdaInfo *em_lambda_find(const char *name) {
    for (int i = 0; i < g_em_lambda_count; i++)
        if (strcmp(g_em_lambdas[i].name, name) == 0) return &g_em_lambdas[i];
    return NULL;
}

/* Clones registered (for dispatch) before their template's env was
 * recorded; flushed when the template is recorded. */
static char **g_em_pending_clones;
static int g_em_pending_count, g_em_pending_cap;

static void em_emit_env_typedef(const char *lname, EmLambdaInfo *info) {
    for (int i = 0; i < info->cap_count; i++) {
        if (info->cap_gen_origins && info->cap_gen_origins[i])
            em_emit_gencl_struct(info->cap_gen_origins[i]);
        else
            em_emit_struct_for(info->cap_types[i]);
    }
    FILE *prev = em_switch(g_em->f_types);
    fprintf(g_em->out, "typedef struct Env_%s { ", lname);
    for (int i = 0; i < info->cap_count; i++) {
        if (info->cap_gen_origins && info->cap_gen_origins[i]) {
            fprintf(g_em->out, "struct GenCl_%s *%sf_%s; ",
                    info->cap_gen_origins[i], info->cap_is_cell[i] ? "*" : "",
                    info->cap_names[i]);
        } else if (info->cap_is_cell[i]) {
            fprintf(g_em->out, "%s *f_%s; ", em_ctype(info->cap_types[i]), info->cap_names[i]);
        } else {
            fprintf(g_em->out, "%s f_%s; ", em_ctype(info->cap_types[i]), info->cap_names[i]);
        }
    }
    fprintf(g_em->out, "} Env_%s;\n", lname);
    fprintf(g_em->out, "static void ro_envrel_%s(void *p) {\n    struct Env_%s *e = p;\n", lname, lname);
    for (int i = 0; i < info->cap_count; i++) {
        const char *ct = info->cap_types[i];
        char field[1024];
        snprintf(field, sizeof field, "e->f_%s", info->cap_names[i]);
        if (info->cap_gen_origins && info->cap_gen_origins[i]) {
            if (info->cap_is_cell[i])
                fprintf(g_em->out, "    ro_release_GenCl_%s(*%s); free(%s);\n",
                        info->cap_gen_origins[i], field, field);
            else
                fprintf(g_em->out, "    ro_release_GenCl_%s(%s);\n",
                        info->cap_gen_origins[i], field);
            continue;
        }
        if (info->cap_is_cell[i]) {
            /* cell: release pointee (refs/results/strings), then the cell box */
            if (strcmp(ct, "string") == 0)
                fprintf(g_em->out, "    ro_release_str(*%s); free(%s);\n", field, field);
            else if (em_is_array_type(ct) || em_is_fn_type(ct) || find_class(ct) || find_enum_fwd(ct))
                fprintf(g_em->out, "    %s(*%s); free(%s);\n", em_release_name_for(ct), field, field);
            else if (em_is_result_type(ct))
                fprintf(g_em->out, "    %s(%s); free(%s);\n", em_release_name_for(ct), field, field);
            else
                fprintf(g_em->out, "    free(%s);\n", field);
            continue;
        }
        if (strcmp(ct, "unknown") == 0) continue;
        if (strcmp(ct, "string") == 0) {
            fprintf(g_em->out, "    ro_release_str(%s);\n", field);
        } else if (em_is_array_type(ct) || em_is_fn_type(ct) || find_class(ct) || find_enum_fwd(ct)) {
            fprintf(g_em->out, "    %s(%s);\n", em_release_name_for(ct), field);
        } else if (em_is_result_type(ct)) {
            fprintf(g_em->out, "    %s(&%s);\n", em_release_name_for(ct), field);
        }
    }
    fputs("    free(e);\n}\n\n", g_em->out);
    g_em->out = prev;
}

static EmLambdaInfo *em_copy_lambda_info(const char *name, EmLambdaInfo *src) {
    if (g_em_lambda_count >= g_em_lambda_cap) {
        g_em_lambda_cap = g_em_lambda_cap ? g_em_lambda_cap * 2 : 16;
        g_em_lambdas = xrealloc(g_em_lambdas, (size_t)g_em_lambda_cap * sizeof(EmLambdaInfo));
    }
    EmLambdaInfo *info = &g_em_lambdas[g_em_lambda_count++];
    memset(info, 0, sizeof *info);
    info->name = (char *)name;
    info->cap_count = src->cap_count;
    info->cap_cap = src->cap_count;
    int n = src->cap_count > 0 ? src->cap_count : 1;
    info->cap_names = xmalloc(sizeof(char *) * (size_t)n);
    info->cap_types = xmalloc(sizeof(char *) * (size_t)n);
    info->cap_gen_origins = xmalloc(sizeof(char *) * (size_t)n);
    info->cap_is_cell = xmalloc(sizeof(int) * (size_t)n);
    info->cap_is_mutable = xmalloc(sizeof(int) * (size_t)n);
    for (int i = 0; i < src->cap_count; i++) {
        info->cap_names[i] = src->cap_names[i];
        info->cap_types[i] = src->cap_types[i];
        info->cap_gen_origins[i] = src->cap_gen_origins ? src->cap_gen_origins[i] : NULL;
        info->cap_is_cell[i] = src->cap_is_cell[i];
        info->cap_is_mutable[i] = src->cap_is_mutable[i];
    }
    return info;
}

static EmLambdaInfo *em_record_lambda(FuncDef *lf, int for_registration) {
    EmLambdaInfo *existing = em_lambda_find(lf->name);
    if (existing) return existing;
    if (lf->lambda_origin) {
        EmLambdaInfo *oinfo = em_lambda_find(lf->lambda_origin);
        if (oinfo) {
            EmLambdaInfo *info = em_copy_lambda_info(lf->name, oinfo);
            em_emit_env_typedef(lf->name, info);
            return info;
        }
        if (for_registration) {
            int dup = 0;
            for (int i = 0; i < g_em_pending_count; i++)
                if (strcmp(g_em_pending_clones[i], lf->name) == 0) dup = 1;
            if (!dup) {
                if (g_em_pending_count >= g_em_pending_cap) {
                    g_em_pending_cap = g_em_pending_cap ? g_em_pending_cap * 2 : 8;
                    g_em_pending_clones = xrealloc(g_em_pending_clones,
                        (size_t)g_em_pending_cap * sizeof(char *));
                }
                g_em_pending_clones[g_em_pending_count++] = xstrdup(lf->name);
            }
            return NULL;
        }
        /* creation site: fall through to stack capture below */
    }
    if (g_em_lambda_count >= g_em_lambda_cap) {
        g_em_lambda_cap = g_em_lambda_cap ? g_em_lambda_cap * 2 : 16;
        g_em_lambdas = xrealloc(g_em_lambdas, (size_t)g_em_lambda_cap * sizeof(EmLambdaInfo));
    }
    EmLambdaInfo *info = &g_em_lambdas[g_em_lambda_count++];
    memset(info, 0, sizeof *info);
    info->name = lf->name;
    /* Capture floor: inside a function, globals (below the saved
     * count) are looked up live, not captured. At top level
     * (globals-init) the frame scope IS the globals, so capture the
     * globals declared so far -- matching the interpreter snapshot. */
    int floor = g_em->in_function_top ? g_globals_saved_count : 0;
    for (int i = g_em->var_count - 1; i >= floor; i--) {
        const char *nm = g_em->vars[i].name;
        int dup = 0;
        for (int j = 0; j < info->cap_count; j++)
            if (strcmp(info->cap_names[j], nm) == 0) dup = 1;
        if (dup) continue;
        if (info->cap_count >= info->cap_cap) {
            info->cap_cap = info->cap_cap ? info->cap_cap * 2 : 8;
            info->cap_names = xrealloc(info->cap_names, (size_t)info->cap_cap * sizeof(char *));
            info->cap_types = xrealloc(info->cap_types, (size_t)info->cap_cap * sizeof(char *));
            info->cap_gen_origins = xrealloc(info->cap_gen_origins, (size_t)info->cap_cap * sizeof(char *));
            info->cap_is_cell = xrealloc(info->cap_is_cell, (size_t)info->cap_cap * sizeof(int));
            info->cap_is_mutable = xrealloc(info->cap_is_mutable, (size_t)info->cap_cap * sizeof(int));
        }
        info->cap_names[info->cap_count] = xstrdup(nm);
        info->cap_types[info->cap_count] = xstrdup(g_em->vars[i].type);
        info->cap_gen_origins[info->cap_count] =
            g_em->vars[i].gen_origin ? xstrdup(g_em->vars[i].gen_origin) : NULL;
        info->cap_is_mutable[info->cap_count] = g_em->vars[i].is_mutable;
        info->cap_is_cell[info->cap_count] =
            g_em->vars[i].is_mutable && lambda_capture_is_cell(lf, nm);
        info->cap_count++;
    }
    em_emit_env_typedef(lf->name, info);
    /* Flush clones registered before this template was recorded. */
    for (int i = 0; i < g_em_pending_count; ) {
        FuncDef *cf = find_function(g_em_pending_clones[i]);
        if (cf && cf->lambda_origin && strcmp(cf->lambda_origin, lf->name) == 0) {
            EmLambdaInfo *ci = em_copy_lambda_info(cf->name, info);
            em_emit_env_typedef(cf->name, ci);
            free(g_em_pending_clones[i]);
            for (int j = i + 1; j < g_em_pending_count; j++)
                g_em_pending_clones[j - 1] = g_em_pending_clones[j];
            g_em_pending_count--;
            continue;
        }
        i++;
    }
    return info;
}

/* ------------------------------------------------------------------ */
/* Static type inference (mirrors the checker)                         */
/* ------------------------------------------------------------------ */

static char *em_infer_type(Expr *e);

static FuncDef *em_resolve_generic_fn(FuncDef *fn, Expr *e); /* below */
static ClassDef *em_resolve_ctor_class(const char *base_name, Expr *e);
static void em_ensure_func_prototype(FuncDef *fn);
static char **em_infer_generic(char **patterns, int npat, char **actuals, int nact,
                               char **params, int nparams, const char *owner);

static char *em_infer_call_type(Expr *e) {
    if (strcmp(e->name, "ex_cmd") == 0 || strcmp(e->name, "ex_lang") == 0 ||
        strcmp(e->name, "ex_cmd_&_lang") == 0) return xstrdup("i64");
    if (strcmp(e->name, "chr") == 0) return xstrdup("string");
    if (strcmp(e->name, "ord") == 0) return xstrdup("i64");
    if (is_math_builtin(e->name) && !find_function(e->name)) {
        if (strcmp(e->name, "abs") == 0) {
            if (e->argc == 0) return xstrdup("i64");
            char *at = em_infer_type(e->args[0]);
            if (strcmp(at, "f64") == 0 || strcmp(at, "f32") == 0) { free(at); return xstrdup("f64"); }
            if (strcmp(at, "u64") == 0) { free(at); return xstrdup("u64"); }
            free(at);
            return xstrdup("i64");
        }
        if (strcmp(e->name, "min") == 0 || strcmp(e->name, "max") == 0) {
            if (e->argc < 2) return xstrdup("i64");
            char *t0 = em_infer_type(e->args[0]);
            char *t1 = em_infer_type(e->args[1]);
            if (ct_is_unknown(t0) || ct_is_unknown(t1)) { free(t0); free(t1); return xstrdup("unknown"); }
            const char *pr = ct_promote(t0, t1);
            char *out = xstrdup(pr);
            free(t0); free(t1);
            return out;
        }
        return xstrdup("f64");
    }
    if (strcmp(e->name, "ok") == 0) {
        if (e->argc == 0) return xstrdup("Result[unknown,unknown]");
        char *it = em_infer_type(e->args[0]);
        char *out = xmalloc(strlen(it) + 18);
        sprintf(out, "Result[%s,unknown]", it);
        free(it);
        return out;
    }
    if (strncmp(e->name, "err_", 4) == 0) {
        char *out = xmalloc(strlen(e->name) + 18);
        sprintf(out, "Result[unknown,%s]", e->name + 4);
        return out;
    }
    if (strcmp(e->name, "name_and_start_wifi") == 0 || strcmp(e->name, "name_and_start_blues") == 0 ||
        strcmp(e->name, "start_wifi_hotspot") == 0 || strcmp(e->name, "stop_wifi_hotspot") == 0 ||
        strcmp(e->name, "wifi_hotspot_active") == 0 || strcmp(e->name, "set_bluetooth_discoverable") == 0) return xstrdup("bool");
    if (strcmp(e->name, "bluetooth_name") == 0) return xstrdup("string");
    if (strcmp(e->name, "hostname") == 0) return xstrdup("string");
    if (is_regex_builtin(e->name))
        return xstrdup(strcmp(e->name, "regex_match") == 0 ? "bool" : "[string]");
    if (is_uuid_builtin(e->name)) return xstrdup("string");
    if (is_webdev_builtin(e->name)) return xstrdup("code");
    if (is_map_builtin(e->name)) {
        if (strcmp(e->name, "make_map") == 0) return xstrdup("map");
        if (strcmp(e->name, "map_keys") == 0) return xstrdup("[string]");
        if (strcmp(e->name, "map_len") == 0) return xstrdup("i64");
        if (strcmp(e->name, "map_put") == 0 || strcmp(e->name, "map_has") == 0 ||
            strcmp(e->name, "map_delete") == 0) return xstrdup("bool");
        return xstrdup("unknown");
    }
    if (is_compress_builtin(e->name)) return xstrdup("string");
    if (is_http_builtin(e->name))
        return xstrdup(strcmp(e->name, "http_status") == 0 ? "i64" : "string");
    if (is_request_builtin(e->name)) {
        if (strcmp(e->name, "make_session") == 0) return xstrdup("i64");
        if (strcmp(e->name, "session_header") == 0 || strcmp(e->name, "session_timeout") == 0)
            return xstrdup("void");
        return xstrdup("response");
    }
    if (is_backend_builtin(e->name)) {
        if (strcmp(e->name, "create_backend") == 0) return xstrdup("i64");
        if (strcmp(e->name, "backend_status") == 0) return xstrdup("i64");
        if (strcmp(e->name, "on_get") == 0 || strcmp(e->name, "on_post") == 0 ||
            strcmp(e->name, "on_put") == 0 || strcmp(e->name, "on_delete") == 0 ||
            strcmp(e->name, "on_patch") == 0 || strcmp(e->name, "on_route") == 0 ||
            strcmp(e->name, "on_not_found") == 0 || strcmp(e->name, "add_health_check") == 0 ||
            strcmp(e->name, "serve_files") == 0) return xstrdup("bool");
        if (strcmp(e->name, "request_method") == 0 || strcmp(e->name, "request_path") == 0 ||
            strcmp(e->name, "request_param") == 0 || strcmp(e->name, "request_query") == 0 ||
            strcmp(e->name, "request_query_or") == 0 || strcmp(e->name, "request_header") == 0 ||
            strcmp(e->name, "request_body") == 0 || strcmp(e->name, "request_ip") == 0 ||
            strcmp(e->name, "backend_get") == 0 || strcmp(e->name, "backend_post") == 0)
            return xstrdup("string");
        return xstrdup("void");
    }
    if (is_io_builtin(e->name)) {
        if (strcmp(e->name, "readln") == 0) return xstrdup("string");
        if (strcmp(e->name, "file_exists") == 0) return xstrdup("bool");
        if (strcmp(e->name, "read_file") == 0) return xstrdup("Result[string,file]");
        if (strcmp(e->name, "write_file") == 0) return xstrdup("Result[void,file]");
        if (strcmp(e->name, "parse_i64") == 0) return xstrdup("Result[i64,parse]");
        return xstrdup("Result[f64,parse]");
    }
    if (find_class(e->name) && !find_function(e->name)) {
        ClassDef *cd = em_resolve_ctor_class(e->name, e);
        return xstrdup(cd ? cd->name : e->name);
    }
    {
        FuncDef *fn = find_function(e->name);
        if (fn) {
            if (fn->type_param_count > 0) fn = em_resolve_generic_fn(fn, e);
            return xstrdup(fn->ret_type ? fn->ret_type : "void");
        }
    }
    {
        const char *vt = em_var_type(e->name);
        if (vt && em_is_fn_type(vt)) {
            const char *gorig = em_var_gen_origin(e->name);
            FuncDef *tmpl = gorig ? find_function(gorig) : NULL;
            if (tmpl && tmpl->type_param_count > 0) {
                char **gargs = NULL;
                int ngargs = 0;
                int gowned = 0;
                if (e->type_arg_count > 0) {
                    gargs = e->type_args;
                    ngargs = e->type_arg_count;
                } else {
                    char **actuals = xmalloc(sizeof(char *) * (size_t)(e->argc > 0 ? e->argc : 1));
                    for (int i = 0; i < e->argc; i++) actuals[i] = em_infer_type(e->args[i]);
                    int save_np = tmpl->type_param_count;
                    gargs = em_infer_generic(tmpl->param_types, tmpl->param_count,
                                             actuals, e->argc,
                                             tmpl->type_params, save_np, tmpl->name);
                    ngargs = save_np;
                    gowned = gargs != NULL;
                    for (int i = 0; i < e->argc; i++) free(actuals[i]);
                    free(actuals);
                }
                if (gargs) {
                    FuncDef *clone = instantiate_lambda_subst(tmpl, tmpl->type_params,
                                                              gargs, ngargs, 1);
                    if (gowned) {
                        for (int i = 0; i < ngargs; i++) free(gargs[i]);
                        free(gargs);
                    }
                    if (clone) return xstrdup(clone->ret_type ? clone->ret_type : "void");
                }
            }
            char **pts = NULL; int npt = 0; char *ret = NULL;
            if (em_fn_sig_parse(vt, &pts, &npt, &ret)) {
                for (int i = 0; i < npt; i++) free(pts[i]);
                free(pts);
                return ret;
            }
        }
    }
    return xstrdup("unknown");
}

static char *em_infer_type(Expr *e) {
    switch (e->kind) {
        case EX_INT: return xstrdup("i64");
        case EX_FLOAT: return xstrdup("f64");
        case EX_STRING: return xstrdup("string");
        case EX_BOOL: return xstrdup("bool");
        case EX_CHAR: return xstrdup("char");
        case EX_VAR: {
            if (!em_var_type(e->name) && colorgirl_find(e->name)) return xstrdup("string");
            const char *t = em_var_type(e->name);
            if (t && e->type_arg_count == 0) return xstrdup(t);
            FuncDef *fn = find_function(e->name);
            if (fn && !fn->is_method) {
                if (fn->type_param_count > 0) {
                    if (e->type_arg_count == fn->type_param_count) {
                        FuncDef *clone = instantiate_func_with_args(fn, e->type_args,
                                                                    e->type_arg_count);
                        em_ensure_func_prototype(clone);
                        return em_fn_type_of_func(clone);
                    }
                    return xstrdup("unknown");
                }
                return em_fn_type_of_func(fn);
            }
            if (t) return xstrdup(t);
            return xstrdup("unknown");
        }
        case EX_MAPSTRING: return xstrdup("map");
        case EX_COLORMOD: return xstrdup("string");
        case EX_UNARY: {
            if (e->op == T_BANG) return xstrdup("bool");
            char *t = em_infer_type(e->left);
            if (strcmp(t, "f64") == 0 || strcmp(t, "f32") == 0 || strcmp(t, "u64") == 0) return t;
            return xstrdup("i64");
        }
        case EX_BINARY: {
            char *lt = em_infer_type(e->left);
            char *rt = em_infer_type(e->right);
            if (e->op == T_ANDAND || e->op == T_OROR || e->op == T_EQEQ ||
                e->op == T_NEQ || e->op == T_LT || e->op == T_LE ||
                e->op == T_GT || e->op == T_GE) return xstrdup("bool");
            if (strcmp(lt, "string") == 0 && strcmp(rt, "string") == 0 && e->op == T_PLUS)
                return xstrdup("string");
            if (e->op == T_SHL || e->op == T_SHR) return xstrdup(ct_promote(lt, lt));
            return xstrdup(ct_promote(lt, rt));
        }
        case EX_ARRAY: {
            if (e->argc == 0) return xstrdup("[unknown]");
            char *elem = em_infer_type(e->args[0]);
            for (int i = 1; i < e->argc; i++) {
                char *t = em_infer_type(e->args[i]);
                char *u = ct_unify_types(elem, t);
                if (u) elem = u;
            }
            char *out = xmalloc(strlen(elem) + 3);
            sprintf(out, "[%s]", elem);
            free(elem);
            return out;
        }
        case EX_JSONLIT: {
            return xstrdup("json");
        }
        case EX_INDEX: {
            char *bt = em_infer_type(e->left);
            if (strcmp(bt, "json") == 0) return xstrdup("json");
            if ((strcmp(bt, "string") == 0 || strcmp(bt, "code") == 0)) return xstrdup("char");
            if (em_is_array_type(bt)) return ct_inner_type(bt);
            return xstrdup("unknown");
        }
        case EX_FIELD: {
            char *bt = em_infer_type(e->left);
            if (strcmp(bt, "map") == 0 && strcmp(e->name, "output") == 0) return xstrdup("string");
            if (strcmp(bt, "table") == 0) {
                if (strcmp(e->name, "rows") == 0 || strcmp(e->name, "cols") == 0) return xstrdup("i64");
                return xstrdup("f64");
            }
            if (strcmp(bt, "response") == 0) {
                if (strcmp(e->name, "status_code") == 0 || strcmp(e->name, "content_length") == 0)
                    return xstrdup("i64");
                if (strcmp(e->name, "ok") == 0) return xstrdup("bool");
                if (strcmp(e->name, "text") == 0 || strcmp(e->name, "url") == 0)
                    return xstrdup("string");
                return xstrdup("unknown");
            }
            if (strcmp(bt, "json") == 0) {
                if (strcmp(e->name, "len") == 0) return xstrdup("i64");
                return xstrdup("json");
            }
            if (strcmp(e->name, "len") == 0 &&
                ((strcmp(bt, "string") == 0 || strcmp(bt, "code") == 0) || em_is_array_type(bt))) return xstrdup("i64");
            if (em_is_result_type(bt)) {
                char *vt = NULL, *ek = NULL;
                result_type_parts(bt, &vt, &ek);
                if (strcmp(e->name, "ok") == 0) return xstrdup("bool");
                if (strcmp(e->name, "kind") == 0 || strcmp(e->name, "message") == 0)
                    return xstrdup("string");
                if (strcmp(e->name, "value") == 0) return xstrdup(vt ? vt : "unknown");
                return xstrdup("unknown");
            }
            {
                ClassDef *cd = find_class(bt);
                if (cd) {
                    FieldDef **allf = NULL;
                    int nallf = class_all_fields(cd, &allf);
                    for (int i = 0; i < nallf; i++)
                        if (strcmp(allf[i]->name, e->name) == 0) {
                            char *r = xstrdup(allf[i]->decl_type);
                            free(allf);
                            return r;
                        }
                    free(allf);
                }
            }
            return xstrdup("unknown");
        }
        case EX_METHOD: {
            if (e->left->kind == EX_VAR && strcmp(e->name, "new") == 0 &&
                find_class(e->left->name)) {
                ClassDef *ncd = em_resolve_ctor_class(e->left->name, e);
                return xstrdup(ncd ? ncd->name : e->left->name);
            }
            char *bt = em_infer_type(e->left);
            if (strcmp(bt, "response") == 0) {
                if (strcmp(e->name, "json") == 0) return xstrdup("json");
                if (strcmp(e->name, "header") == 0 || strcmp(e->name, "header_or") == 0)
                    return xstrdup("string");
                if (strcmp(e->name, "has_header") == 0) return xstrdup("bool");
                return xstrdup("unknown");
            }
            if (em_is_result_type(bt) && strcmp(e->name, "unwrap") == 0) {
                char *vt = NULL, *ek = NULL;
                result_type_parts(bt, &vt, &ek);
                return xstrdup(vt ? vt : "unknown");
            }
            if (strcmp(bt, "bool") == 0 && strcmp(e->name, "create_password") == 0) return xstrdup("bool");
            if (strcmp(e->name, "len") == 0 &&
                ((strcmp(bt, "string") == 0 || strcmp(bt, "code") == 0) || em_is_array_type(bt) ||
                 strcmp(bt, "json") == 0)) return xstrdup("i64");
            if (em_is_array_type(bt)) {
                if (strcmp(e->name, "pop") == 0) return ct_inner_type(bt);
                if (strcmp(e->name, "join") == 0) return xstrdup("string");
                if (strcmp(e->name, "contains") == 0) return xstrdup("bool");
                return xstrdup("void");
            }
            if ((strcmp(bt, "string") == 0 || strcmp(bt, "code") == 0)) {
                if (strcmp(e->name, "byte_len") == 0 || strcmp(e->name, "byte_at") == 0 ||
                    strcmp(e->name, "find_byte") == 0) return xstrdup("i64");
                if (strcmp(e->name, "byte_slice") == 0) return xstrdup("string");
                if (strcmp(e->name, "contains") == 0 || strcmp(e->name, "starts_with") == 0 ||
                    strcmp(e->name, "ends_with") == 0) return xstrdup("bool");
                if (strcmp(e->name, "split") == 0) return xstrdup("[string]");
                return xstrdup("string");
            }
            {
                char mangled[512];
                snprintf(mangled, sizeof mangled, "%s.%s", bt, e->name);
                FuncDef *fn = find_function(mangled);
                if (fn) {
                    if (fn->type_param_count > 0) fn = em_resolve_generic_fn(fn, e);
                    return xstrdup(fn->ret_type ? fn->ret_type : "void");
                }
                {
                    InterfaceDef *id = find_iface(bt);
                    if (id) for (int i = 0; i < id->method_count; i++)
                        if (strcmp(id->methods[i].name, e->name) == 0)
                            return xstrdup(id->methods[i].ret_type ? id->methods[i].ret_type : "void");
                }
                FuncDef *vfn = find_method_virtual(bt, NULL, e->name);
                if (vfn) {
                    if (vfn->type_param_count > 0) vfn = em_resolve_generic_fn(vfn, e);
                    return xstrdup(vfn->ret_type ? vfn->ret_type : "void");
                }
                /* closure-typed field call */
                ClassDef *cd = find_class(bt);
                if (cd) {
                    FieldDef **allf = NULL;
                    int nallf = class_all_fields(cd, &allf);
                    for (int i = 0; i < nallf; i++) {
                        if (strcmp(allf[i]->name, e->name) == 0 &&
                            em_is_fn_type(allf[i]->decl_type)) {
                            char **pp = NULL; int nn = 0; char *rr = NULL;
                            char *r = NULL;
                            if (em_fn_sig_parse(allf[i]->decl_type, &pp, &nn, &rr)) r = rr;
                            if (pp) { for (int k = 0; k < nn; k++) free(pp[k]); free(pp); }
                            free(allf);
                            return r ? r : xstrdup("unknown");
                        }
                    }
                    free(allf);
                }
            }
            return xstrdup("unknown");
        }
        case EX_SLICE: {
            char *bt = em_infer_type(e->left);
            return bt;   /* same type as the sliced value */
        }
        case EX_ENUMVAL: {
            EnumDef *ed = find_enum_fwd(e->name);
            if (ed && ed->type_param_count > 0) {
                VariantDef *vd = NULL;
                for (int i = 0; i < ed->variant_count; i++)
                    if (strcmp(ed->variants[i].name, e->err_kind) == 0) { vd = &ed->variants[i]; break; }
                if (vd) {
                    char **actuals = xmalloc(sizeof(char *) * (size_t)(e->argc > 0 ? e->argc : 1));
                    for (int i = 0; i < e->argc; i++) actuals[i] = em_infer_type(e->args[i]);
                    int save_np = ed->type_param_count;
                    char **gargs = em_infer_generic(vd->payload_types, vd->payload_count,
                                                    actuals, e->argc,
                                                    ed->type_params, save_np, ed->name);
                    for (int i = 0; i < e->argc; i++) free(actuals[i]);
                    free(actuals);
                    if (gargs) {
                        EnumDef *clone = instantiate_enum_with_args(ed, gargs, save_np, NULL);
                        for (int i = 0; i < save_np; i++) free(gargs[i]);
                        free(gargs);
                        if (clone) return xstrdup(clone->name);
                    }
                }
            }
            return xstrdup(e->name);
        }
        case EX_CLOSURE: {
            FuncDef *lf = find_function(e->name);
            if (lf) return em_fn_type_of_func(lf);
            return xstrdup("unknown");
        }
        case EX_INVOKE: {
            if (e->left->kind == EX_VAR) {
                const char *gorig = em_var_gen_origin(e->left->name);
                FuncDef *tmpl = gorig ? find_function(gorig) : NULL;
                if (tmpl && tmpl->type_param_count > 0) {
                    char **gargs = NULL;
                    int ngargs = 0;
                    int gowned = 0;
                    if (e->type_arg_count > 0) {
                        gargs = e->type_args;
                        ngargs = e->type_arg_count;
                    } else {
                        char **actuals = xmalloc(sizeof(char *) * (size_t)(e->argc > 0 ? e->argc : 1));
                        for (int i = 0; i < e->argc; i++) actuals[i] = em_infer_type(e->args[i]);
                        int save_np = tmpl->type_param_count;
                        gargs = em_infer_generic(tmpl->param_types, tmpl->param_count,
                                                 actuals, e->argc,
                                                 tmpl->type_params, save_np, tmpl->name);
                        ngargs = save_np;
                        gowned = gargs != NULL;
                        for (int i = 0; i < e->argc; i++) free(actuals[i]);
                        free(actuals);
                    }
                    if (gargs) {
                        FuncDef *clone = instantiate_lambda_subst(tmpl, tmpl->type_params,
                                                                  gargs, ngargs, 1);
                        if (gowned) {
                            for (int i = 0; i < ngargs; i++) free(gargs[i]);
                            free(gargs);
                        }
                        if (clone) return xstrdup(clone->ret_type ? clone->ret_type : "void");
                    }
                }
            }
            char *ft = em_infer_type(e->left);
            char **pts = NULL; int npt = 0; char *ret = NULL;
            char *r = xstrdup("unknown");
            if (em_fn_sig_parse(ft, &pts, &npt, &ret)) { free(r); r = ret; }
            if (pts) { for (int i = 0; i < npt; i++) free(pts[i]); free(pts); }
            free(ft);
            return r;
        }
        case EX_CALL: return em_infer_call_type(e);
        case EX_PRINT: return xstrdup(strcmp(e->name, "sprint") == 0 ? "string" : "void");
        case EX_TRY: {
            char *t = em_infer_type(e->left);
            char *vt = NULL, *ek = NULL;
            if (result_type_parts(t, &vt, &ek)) return vt ? vt : xstrdup("unknown");
            return t;
        }
    }
    return xstrdup("unknown");
}

/* ------------------------------------------------------------------ */
/* Small emission helpers                                              */
/* ------------------------------------------------------------------ */

static void em_ind(int n) { for (int i = 0; i < n; i++) fputs("    ", g_em->out); }
static void em_line(const char *s) { em_ind(g_em->indent); fputs(s, g_em->out); fputc('\n', g_em->out); }
static void em_fmtln(const char *fmt, ...) {
    char buf[4096];
    va_list ap; va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    em_ind(g_em->indent);
    fputs(buf, g_em->out);
    fputc('\n', g_em->out);
}

static void em_c_string(const char *s) {
    fputc('"', g_em->out);
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        if (c == '"') fputs("\\\"", g_em->out);
        else if (c == '\\') fputs("\\\\", g_em->out);
        else if (c == '\n') fputs("\\n", g_em->out);
        else if (c == '\t') fputs("\\t", g_em->out);
        else if (c == '\r') fputs("\\r", g_em->out);
        else if (c < 32 || c >= 127) fprintf(g_em->out, "\\x%02x", c);
        else fputc(c, g_em->out);
    }
    fputc('"', g_em->out);
}

static int em_tmp(void) { return g_em->temp_counter++; }

static const char *em_binary_op(TokType op) {
    switch (op) {
        case T_PLUS: return "+"; case T_MINUS: return "-";
        case T_STAR: return "*"; case T_SLASH: return "/";
        case T_PERCENT: return "%"; case T_EQEQ: return "==";
        case T_NEQ: return "!="; case T_LT: return "<";
        case T_LE: return "<="; case T_GT: return ">";
        case T_GE: return ">="; case T_ANDAND: return "&&";
        case T_OROR: return "||";
        case T_BITAND: return "&"; case T_BITOR: return "|";
        case T_BITXOR: return "^"; case T_SHL: return "<<";
        case T_SHR: return ">>"; default: return "+";
    }
}

/* The C name of a plain function or method. Generic canonical names
 * (Box<i64>.get, first<i64>) are sanitized to valid C identifiers. */
static void em_fn_cname(const char *name, FILE *out) {
    const char *dot = strchr(name, '.');
    if (dot) {
        char *cls = xstrndup(name, (size_t)(dot - name));
        char *cs = em_type_suffix(cls);
        char *ms = em_type_suffix(dot + 1);
        fprintf(out, "ro_m_%s_%s", cs, ms);
        free(cls); free(cs); free(ms);
    } else {
        char *s = em_type_suffix(name);
        fprintf(out, "ro_fn_%s", s);
        free(s);
    }
}

/* Plain (non-method, non-lambda, non-template) functions are emitted
 * twice: an _impl taking the call depth as a leading int64_t parameter
 * (so direct plain-to-plain recursion carries depth in a register
 * instead of load/store-ing the ro_depth global on every call), and
 * the public ro_fn_ wrapper with the usual signature, which syncs the
 * global depth around the impl. Indirect/method/defer calls from an
 * impl re-sync ro_depth = __ro_depth first (em_depth_sync), so the
 * 1000-deep cap counts identically across the boundary. */
static int em_is_plain_depth_fn(FuncDef *fn) {
    return fn && !fn->is_method && fn->type_param_count == 0 &&
           !em_is_lambda_name(fn->name);
}

static void em_fn_cname_impl(const char *name, FILE *out) {
    char *s = em_type_suffix(name);
    fprintf(out, "ro_fn_%s_impl", s);
    free(s);
}

static void em_depth_sync(void) {
    if (g_em->cur_depth_reg) fputs("ro_depth = __ro_depth; ", g_em->out);
}

/* Infer generic type arguments in codegen from already-inferred
 * argument types (mirrors the checker). Returns malloc'd args or NULL. */
static char **em_infer_generic(char **patterns, int npat, char **actuals, int nact,
                               char **params, int nparams, const char *owner) {
    TypeBinds binds = {0};
    int n = npat < nact ? npat : nact;
    for (int i = 0; i < n; i++) {
        if (!generic_unify(patterns[i], actuals[i], params, nparams, &binds)) {
            binds_free(&binds);
            return NULL;
        }
    }
    if (g_em_expected) {
        char *eb = NULL;
        char **ea = NULL;
        int nea = 0;
        if (generic_parse_application(g_em_expected, &eb, &ea, &nea) &&
            strcmp(eb, owner) == 0 && nea == nparams)
            for (int i = 0; i < nparams; i++)
                if (!binds_find(&binds, params[i]))
                    binds_add(&binds, params[i], ea[i]);
        free(eb);
        gen_free_parts(ea, nea);
    }
    char **args = NULL;
    if (!generic_binds_to_args(&binds, params, nparams, &args)) {
        binds_free(&binds);
        return NULL;
    }
    binds_free(&binds);
    return args;
}

/* Emit a function prototype into the proto stream once (lazy clones). */
static void em_ensure_func_prototype(FuncDef *fn) {
    if (!fn || fn->type_param_count > 0) return;
    if (fn->is_method) {
        ClassDef *owner = find_class(fn->class_name);
        if (owner && classdef_is_template(owner)) return;
    }
    char key[1200];
    {
        /* sanitized C name as the seen key */
        const char *dot = strchr(fn->name, '.');
        if (dot) {
            char *cls = xstrndup(fn->name, (size_t)(dot - fn->name));
            char *cs = em_type_suffix(cls);
            char *ms = em_type_suffix(dot + 1);
            snprintf(key, sizeof key, "ro_m_%s_%s", cs, ms);
            free(cls); free(cs); free(ms);
        } else {
            char *s = em_type_suffix(fn->name);
            snprintf(key, sizeof key, "ro_fn_%s", s);
            free(s);
        }
    }
    if (em_struct_seen(key)) return;
    em_struct_mark(key);
    FILE *prev = em_switch(g_em->f_proto);
    em_prototype(fn);
    g_em->out = prev;
}

/* Resolve a plain generic function call to its concrete clone. */
static FuncDef *em_resolve_generic_fn(FuncDef *fn, Expr *e) {
    if (!fn || fn->type_param_count == 0) return fn;
    FuncDef *clone;
    if (e->type_arg_count > 0) {
        if (e->type_arg_count != fn->type_param_count) return fn;
        clone = instantiate_func_with_args(fn, e->type_args, e->type_arg_count);
    } else {
        char **actuals = xmalloc(sizeof(char *) * (size_t)(e->argc > 0 ? e->argc : 1));
        for (int i = 0; i < e->argc; i++) actuals[i] = em_infer_type(e->args[i]);
        int save_np = fn->type_param_count;
        char **gargs = em_infer_generic(fn->param_types, fn->param_count,
                                        actuals, e->argc,
                                        fn->type_params, save_np, fn->name);
        for (int i = 0; i < e->argc; i++) free(actuals[i]);
        free(actuals);
        if (!gargs) return fn;
        clone = instantiate_func_with_args(fn, gargs, save_np);
        for (int i = 0; i < save_np; i++) free(gargs[i]);
        free(gargs);
    }
    em_ensure_func_prototype(clone);
    return clone;
}

/* Resolve a generic class construction to its concrete clone. */
static ClassDef *em_resolve_ctor_class(const char *base_name, Expr *e) {
    ClassDef *cd = find_class(base_name);
    if (!cd) return NULL;
    if (cd->type_param_count == 0 && e->type_arg_count == 0) return cd;
    if (e->type_arg_count > 0) {
        if (e->type_arg_count != cd->type_param_count) return cd;
        return instantiate_class_with_args(cd, e->type_args, e->type_arg_count, NULL);
    }
    FieldDef **allf = NULL;
    int nallf = class_all_fields(cd, &allf);
    char **patterns = xmalloc(sizeof(char *) * (size_t)(nallf > 0 ? nallf : 1));
    for (int i = 0; i < nallf; i++) patterns[i] = allf[i]->decl_type;
    free(allf);
    char **actuals = xmalloc(sizeof(char *) * (size_t)(e->argc > 0 ? e->argc : 1));
    for (int i = 0; i < e->argc; i++) actuals[i] = em_infer_type(e->args[i]);
    int save_np = cd->type_param_count;
    char **gargs = em_infer_generic(patterns, nallf, actuals, e->argc,
                                    cd->type_params, save_np, cd->name);
    free(patterns);
    for (int i = 0; i < e->argc; i++) free(actuals[i]);
    free(actuals);
    if (!gargs) return cd;
    ClassDef *clone = instantiate_class_with_args(cd, gargs, save_np, NULL);
    for (int i = 0; i < save_np; i++) free(gargs[i]);
    free(gargs);
    if (clone) em_emit_struct_for(clone->name);
    return clone;
}

/* ------------------------------------------------------------------ */
/* Typed expression emission                                           */
/* ------------------------------------------------------------------ */

static void em_expr(Expr *e, const char *expected);
static void em_expr_raw(Expr *e, const char *expected);

/* Wrap a value in the generic RoVal box for prt_ formatting. */
/* Does evaluating this expression produce a fresh owned reference
 * (transferring a ref the caller must release when discarded)?
 * Variables/fields/elements of existing holders borrow instead. */
static int em_produces_owned(Expr *e) {
    if (!e) return 0;
    switch (e->kind) {
        case EX_CALL: case EX_ENUMVAL: case EX_ARRAY: case EX_CLOSURE: case EX_JSONLIT:
        case EX_SLICE: case EX_INVOKE:
            return 1;
        case EX_METHOD: {
            if (strcmp(e->name, "value") == 0 || strcmp(e->name, "unwrap") == 0) {
                char *bt = em_infer_type(e->left);
                int isres = bt && em_is_result_type(bt);
                free(bt);
                if (isres) return em_produces_owned(e->left);
            }
            return 1;
        }
        case EX_TRY: return em_produces_owned(e->left);
        case EX_FIELD: return em_produces_owned(e->left);
        case EX_INDEX: return em_produces_owned(e->left);
        case EX_BINARY: return e->op == T_PLUS;
        default: return 0;
    }
}

/* Borrowed-alias producers: retaining is required when storing
 * these into a holder (fresh-owned producers transfer instead). */
static int em_is_alias_expr(Expr *e) {
    return e && (e->kind == EX_VAR || e->kind == EX_FIELD ||
                 e->kind == EX_INDEX || e->kind == EX_TRY) &&
           !em_produces_owned(e);
}

static int em_is_alias_expr_m(Expr *e) {
    return e && (e->kind == EX_VAR || e->kind == EX_FIELD ||
                 e->kind == EX_INDEX || e->kind == EX_TRY ||
                 e->kind == EX_METHOD) &&
           !em_produces_owned(e);
}

static int em_is_owned_temp(Expr *e) {
    char *t = em_infer_type(e);
    int r = t && em_is_owned_type(t) && em_produces_owned(e);
    free(t);
    return r;
}

/* Should a call-argument temp (declared with param type pt, or the
 * argument's inferred type when pt is NULL) be released after the
 * call? Only fresh-owned temporaries: the callee's param retain/
 * release balances itself, leaving the caller's fresh ref behind. */
static int em_arg_temp_released(const char *pt, Expr *arg) {
    if (!em_produces_owned(arg)) return 0;
    if (pt) return em_is_owned_type(pt);
    return em_is_owned_temp(arg);
}

static void em_emit_temp_release(const char *type, const char *temp_expr) {
    char *rel = em_release_call(type, temp_expr);
    if (rel) { fprintf(g_em->out, "%s; ", rel); free(rel); }
}

static void em_boxed(Expr *e) {
    char *t = em_infer_type(e);
    if (e->kind == EX_CALL &&
        (strcmp(e->name, "map_get") == 0 || strcmp(e->name, "map_get_or") == 0)) {
        em_expr(e, "unknown");
        free(t);
        return;
    }
    if (e->kind == EX_VAR && em_var_is_rowval(e->name)) {
        /* SQL row variables are already RoVal locals. */
        fprintf(g_em->out, "v_%s", e->name);
        free(t);
        return;
    }
    if (strcmp(t, "string") == 0 || strcmp(t, "code") == 0) {
        fputs("ro_str(", g_em->out);
        em_expr(e, "string");
        fputc(')', g_em->out);
    } else if (ct_is_float_type(t)) {
        fputs("ro_flt(", g_em->out);
        em_expr(e, t);
        fputc(')', g_em->out);
    } else if (strcmp(t, "bool") == 0) {
        fputs("ro_bool(", g_em->out);
        em_expr(e, "bool");
        fputc(')', g_em->out);
    } else if (strcmp(t, "char") == 0) {
        fputs("ro_chr(", g_em->out);
        em_expr(e, "char");
        fputc(')', g_em->out);
    } else if (em_is_array_type(t)) {
        char *s = em_array_struct_name(t);
        em_emit_struct_for(t);
        fprintf(g_em->out, "ro_box_%s(", s);
        em_expr(e, t);
        fputc(')', g_em->out);
    } else if (em_is_result_type(t)) {
        char *s = em_result_struct_name(t);
        em_emit_struct_for(t);
        fprintf(g_em->out, "ro_box_%s(", s);
        em_expr(e, t);
        fputc(')', g_em->out);
    } else if (find_enum_fwd(t)) {
        em_emit_struct_for(t);
        fprintf(g_em->out, "ro_box_Enum_%s(", em_type_suffix(t));
        em_expr(e, t);
        fputc(')', g_em->out);
    } else if (em_is_fn_type(t) && em_type_is_generic_fn(t)) {
        fputs("ro_box_gencl(", g_em->out);
        em_expr(e, t);
        fputc(')', g_em->out);
    } else if (em_is_fn_type(t)) {
        char *s = em_closure_struct_name(t);
        em_emit_struct_for(t);
        fprintf(g_em->out, "ro_box_%s(", s);
        em_expr(e, t);
        fputc(')', g_em->out);
        free(s);
    } else if (strcmp(t, "map") == 0) {
        fputs("ro_box_map((RoMap *)(", g_em->out);
        em_expr(e, t);
        fputs("))", g_em->out);
    } else if (strcmp(t, "table") == 0) {
        fputs("ro_box_table((RoData *)(", g_em->out);
        em_expr(e, t);
        fputs("))", g_em->out);
    } else if (strcmp(t, "response") == 0) {
        fputs("ro_box_response((RoResponse *)(", g_em->out);
        em_expr(e, t);
        fputs("))", g_em->out);
    } else if (strcmp(t, "json") == 0) {
        fputs("ro_box_json((", g_em->out);
        em_expr(e, t);
        fputs("))", g_em->out);
    } else if (strcmp(t, "job") == 0 || strcmp(t, "lock") == 0 || strcmp(t, "event") == 0 ||
               strcmp(t, "semaphore") == 0 || strcmp(t, "condition") == 0 ||
               strcmp(t, "barrier") == 0 || strcmp(t, "queue") == 0 || strcmp(t, "shared") == 0) {
        const char *bf = strcmp(t, "job") == 0 ? "ro_box_job" :
                         strcmp(t, "lock") == 0 ? "ro_box_lock" :
                         strcmp(t, "event") == 0 ? "ro_box_event" :
                         strcmp(t, "semaphore") == 0 ? "ro_box_sem" :
                         strcmp(t, "condition") == 0 ? "ro_box_cond" :
                         strcmp(t, "barrier") == 0 ? "ro_box_barrier" :
                         strcmp(t, "queue") == 0 ? "ro_box_queue" : "ro_box_shared";
        fprintf(g_em->out, "%s((", bf);
        em_expr(e, t);
        fputs("))", g_em->out);
    } else if (strcmp(t, "hasher") == 0) {
        fputs("ro_box_hasher((", g_em->out);
        em_expr(e, t);
        fputs("))", g_em->out);
    } else if (find_class(t)) {
        em_emit_struct_for(t);
        fprintf(g_em->out, "ro_box_Class_%s(", em_type_suffix(t));
        em_expr(e, t);
        fputc(')', g_em->out);
    } else if (t && t[0] == 'u' && ct_is_int_type(t)) {
        fputs("ro_uint(", g_em->out);
        em_expr(e, t);
        fputc(')', g_em->out);
    } else {
        fputs("ro_int(", g_em->out);
        em_expr(e, "i64");
        fputc(')', g_em->out);
    }
    free(t);
}

/* Emit an expression in truthiness position. */
static void em_truthy(Expr *e) {
    char *t = em_infer_type(e);
    if (strcmp(t, "json") == 0) {
        fputs("ro_json_truthy((RoJson *)(", g_em->out);
        em_expr(e, "json");
        fputs("))", g_em->out);
        free(t);
        return;
    }
    if (e->kind == EX_VAR && em_var_is_rowval(e->name)) {
        fprintf(g_em->out, "(v_%s.tag == 1 ? v_%s.f != 0 : v_%s.tag == 4 ? (v_%s.s && v_%s.s[0]) : v_%s.tag == 5 ? v_%s.ptr != NULL : v_%s.i != 0)",
                e->name, e->name, e->name, e->name, e->name, e->name, e->name, e->name);
        free(t);
        return;
    }
    if (em_is_owned_temp(e)) {
        /* fresh-owned condition: evaluate once, test, release */
        int id = em_tmp();
        char tb[64];
        fprintf(g_em->out, "({ %s __t%d = ", em_ctype(t), id);
        em_expr(e, t);
        fprintf(g_em->out, "; int __r%d = ", id);
        if (strcmp(t, "string") == 0)
            fprintf(g_em->out, "__t%d && *__t%d", id, id);
        else if (em_is_result_type(t))
            fprintf(g_em->out, "__t%d.ok", id);
        else
            fprintf(g_em->out, "__t%d != 0", id);
        fputs("; ", g_em->out);
        snprintf(tb, sizeof tb, "__t%d", id);
        em_emit_temp_release(t, tb);
        fprintf(g_em->out, "__r%d; })", id);
        free(t);
        return;
    }
    if (strcmp(t, "string") == 0) {
        fputs("(strlen(", g_em->out);
        em_expr(e, "string");
        fputs(") > 0)", g_em->out);
    } else if (em_is_result_type(t)) {
        fputs("(", g_em->out);
        em_expr(e, t);
        fputs(").ok", g_em->out);
    } else {
        em_expr(e, NULL);
    }
    free(t);
}

/* Generic-method dispatchers (B10+): one dispatcher per
 * (declared type, method, type-args) instantiation, registered at
 * call sites and defined after all bodies. */
typedef struct {
    char *key;
    char *decl;
    char *method;
    char **args;
    int nargs;
    int is_super;
    char *cname;
    char *ret;
    char **param_types;
    int param_count;
} GenDisp;

static GenDisp *g_gdisps;
static int g_gdisp_count, g_gdisp_cap;

static GenDisp *em_gdisp_ensure(const char *decl, const char *method, int is_super,
                                FuncDef *tmpl, char **args, int nargs);
static void em_emit_generic_method_call(Expr *e, const char *bt, const char *decl,
                                        int is_super, FuncDef *tmpl,
                                        char **args, int nargs);

/* Generic-closure invokers (B10+): one dispatcher per
 * (template, type-args) instantiation, registered at call sites and
 * defined after all bodies (like generic-method dispatchers). */
typedef struct {
    char *key;
    char *origin;
    char *cname;
    char *clone_name;
    char *ret;
    char **param_types;
    int param_count;
} GenInv;

static GenInv *g_ginvs;
static int g_ginv_count, g_ginv_cap;

static GenInv *em_ginv_ensure(FuncDef *tmpl, char **args, int nargs) {
    StrBuf kb = {0};
    sb_puts(&kb, tmpl->name);
    sb_putc(&kb, '<');
    for (int i = 0; i < nargs; i++) {
        if (i) sb_putc(&kb, ',');
        sb_puts(&kb, args[i]);
    }
    sb_putc(&kb, '>');
    char *key = kb.buf ? kb.buf : xstrdup("");
    for (int i = 0; i < g_ginv_count; i++) {
        if (strcmp(g_ginvs[i].key, key) == 0) {
            free(key);
            return &g_ginvs[i];
        }
    }
    FuncDef *clone = instantiate_lambda_subst(tmpl, tmpl->type_params, args, nargs, 1);
    if (!clone) clone = tmpl;
    em_ensure_func_prototype(clone);
    em_record_lambda(clone, 1);
    if (g_ginv_count >= g_ginv_cap) {
        g_ginv_cap = g_ginv_cap ? g_ginv_cap * 2 : 8;
        g_ginvs = xrealloc(g_ginvs, (size_t)g_ginv_cap * sizeof(GenInv));
    }
    GenInv *gd = &g_ginvs[g_ginv_count++];
    memset(gd, 0, sizeof *gd);
    gd->key = key;
    gd->origin = xstrdup(tmpl->name);
    gd->clone_name = xstrdup(clone->name);
    {
        char *suf = em_type_suffix(key);
        gd->cname = xmalloc(strlen(suf) + 12);
        sprintf(gd->cname, "ro_ginv_%s", suf);
        free(suf);
    }
    gd->ret = xstrdup(clone->ret_type ? clone->ret_type : "void");
    gd->param_count = clone->param_count;
    gd->param_types = xmalloc(sizeof(char *) * (size_t)(gd->param_count > 0 ? gd->param_count : 1));
    for (int i = 0; i < gd->param_count; i++)
        gd->param_types[i] = xstrdup(clone->param_types[i]);
    {
        FILE *prev = em_switch(g_em->f_proto);
        fprintf(g_em->out, "static %s %s(void *", em_ctype(gd->ret), gd->cname);
        for (int i = 0; i < gd->param_count; i++)
            fprintf(g_em->out, ", %s", em_ctype(gd->param_types[i]));
        fputs(");\n", g_em->out);
        g_em->out = prev;
    }
    return gd;
}

static void em_generic_invokers(void) {
    for (int i = 0; i < g_ginv_count; i++) {
        GenInv *gd = &g_ginvs[i];
        char *suf = em_type_suffix(gd->clone_name);
        fprintf(g_em->out, "static %s %s(void *__env", em_ctype(gd->ret), gd->cname);
        for (int pi = 0; pi < gd->param_count; pi++)
            fprintf(g_em->out, ", %s a%d", em_ctype(gd->param_types[pi]), pi);
        fprintf(g_em->out, ") {\n    %sro_fn_%s(__env",
                strcmp(gd->ret, "void") == 0 ? "" : "return ", suf);
        for (int pi = 0; pi < gd->param_count; pi++)
            fprintf(g_em->out, ", a%d", pi);
        fputs(");\n}\n", g_em->out);
        free(suf);
    }
}

/* Emit a call through a closure value: pre-evaluate callee and args
 * left-to-right into temps, then (*call)(env, args...). Callee source:
 * an Expr (EX_INVOKE), or a variable name (EX_CALL on a closure var). */
static void em_emit_invoke_through(const char *fntype, Expr *call_e,
                                   Expr *callee_e, const char *var_name) {
    char **pts = NULL;
    int npt = 0;
    char *ret = NULL;
    em_fn_sig_parse(fntype, &pts, &npt, &ret);
    if (var_name) {
        const char *gorig = em_var_gen_origin(var_name);
        FuncDef *tmpl = gorig ? find_function(gorig) : NULL;
        if (tmpl && tmpl->type_param_count > 0) {
            char **gargs = NULL;
            int ngargs = 0;
            int gowned = 0;
            if (call_e->type_arg_count > 0) {
                gargs = call_e->type_args;
                ngargs = call_e->type_arg_count;
            } else {
                char **actuals = xmalloc(sizeof(char *) * (size_t)(call_e->argc > 0 ? call_e->argc : 1));
                for (int i = 0; i < call_e->argc; i++) actuals[i] = em_infer_type(call_e->args[i]);
                int save_np = tmpl->type_param_count;
                gargs = em_infer_generic(tmpl->param_types, tmpl->param_count,
                                         actuals, call_e->argc,
                                         tmpl->type_params, save_np, tmpl->name);
                ngargs = save_np;
                gowned = gargs != NULL;
                for (int i = 0; i < call_e->argc; i++) free(actuals[i]);
                free(actuals);
            }
            if (gargs) {
                GenInv *gd = em_ginv_ensure(tmpl, gargs, ngargs);
                if (gowned) {
                    for (int i = 0; i < ngargs; i++) free(gargs[i]);
                    free(gargs);
                }
                em_emit_gencl_struct(gorig);
                int base = em_tmp();
                int gisvoid = strcmp(gd->ret, "void") == 0;
                char **geff = xmalloc(sizeof(char *) * (size_t)(call_e->argc > 0 ? call_e->argc : 1));
                int *grelf = xmalloc(sizeof(int) * (size_t)(call_e->argc > 0 ? call_e->argc : 1));
                int gnrel = 0;
                for (int i = 0; i < call_e->argc; i++) {
                    const char *pt = i < gd->param_count ? gd->param_types[i] : NULL;
                    char *at = em_infer_type(call_e->args[i]);
                    geff[i] = xstrdup(pt ? pt : at);
                    grelf[i] = em_arg_temp_released(pt, call_e->args[i]);
                    if (grelf[i]) gnrel++;
                    free(at);
                }
                fputs("({ ", g_em->out);
                fprintf(g_em->out, "struct GenCl_%s * __recv%d = v_%s; ", gorig, base, var_name);
                for (int i = 0; i < call_e->argc; i++) {
                    const char *pt = i < gd->param_count ? gd->param_types[i] : NULL;
                    em_emit_struct_for(geff[i]);
                    fprintf(g_em->out, "%s%s __a%d_%d = ",
                            i ? "; " : "", em_ctype(geff[i]), base, i);
                    em_expr(call_e->args[i], pt);
                }
                if (call_e->argc) fputs("; ", g_em->out);
                em_depth_sync();
                if (gnrel && !gisvoid) fprintf(g_em->out, "%s __res%d = ", em_ctype(gd->ret), base);
                fprintf(g_em->out, "%s(__recv%d->env", gd->cname, base);
                for (int i = 0; i < call_e->argc; i++)
                    fprintf(g_em->out, ", __a%d_%d", base, i);
                fputs("); ", g_em->out);
                if (gnrel) {
                    for (int i = 0; i < call_e->argc; i++) {
                        if (!grelf[i]) continue;
                        char tb2[64];
                        snprintf(tb2, sizeof tb2, "__a%d_%d", base, i);
                        em_emit_temp_release(geff[i], tb2);
                    }
                    if (!gisvoid) fprintf(g_em->out, "__res%d; })", base);
                    else fputs("(void)0; })", g_em->out);
                } else {
                    fputs("})", g_em->out);
                }
                for (int i = 0; i < call_e->argc; i++) free(geff[i]);
                free(geff);
                free(grelf);
                if (pts) { for (int i = 0; i < npt; i++) free(pts[i]); free(pts); }
                free(ret);
                return;
            }
        }
    }
    em_emit_struct_for(fntype);
    int base = em_tmp();
    int rel_recv = !var_name && callee_e && em_is_owned_temp(callee_e);
    char **eff = xmalloc(sizeof(char *) * (size_t)(call_e->argc > 0 ? call_e->argc : 1));
    int *relf = xmalloc(sizeof(int) * (size_t)(call_e->argc > 0 ? call_e->argc : 1));
    int nrel = rel_recv ? 1 : 0;
    int isvoid = !ret || strcmp(ret, "void") == 0;
    for (int i = 0; i < call_e->argc; i++) {
        const char *pt = i < npt ? pts[i] : NULL;
        char *at = em_infer_type(call_e->args[i]);
        eff[i] = xstrdup(pt ? pt : at);
        relf[i] = em_arg_temp_released(pt, call_e->args[i]);
        if (relf[i]) nrel++;
        free(at);
    }
    fputs("({ ", g_em->out);
    fprintf(g_em->out, "%s __recv%d = ", em_ctype(fntype), base);
    if (var_name) fprintf(g_em->out, "v_%s", var_name);
    else em_expr(callee_e, fntype);
    for (int i = 0; i < call_e->argc; i++) {
        const char *pt = i < npt ? pts[i] : NULL;
        em_emit_struct_for(eff[i]);
        fprintf(g_em->out, "; %s __a%d_%d = ", em_ctype(eff[i]), base, i);
        em_expr(call_e->args[i], pt);
    }
    fputs("; ", g_em->out);
    em_depth_sync();
    if (nrel && !isvoid) fprintf(g_em->out, "%s __res%d = ", em_ctype(ret), base);
    fprintf(g_em->out, "__recv%d->call(__recv%d->env", base, base);
    for (int i = 0; i < call_e->argc; i++)
        fprintf(g_em->out, ", __a%d_%d", base, i);
    fputs("); ", g_em->out);
    if (nrel) {
        char tb[64];
        if (rel_recv) {
            snprintf(tb, sizeof tb, "__recv%d", base);
            em_emit_temp_release(fntype, tb);
        }
        for (int i = 0; i < call_e->argc; i++) {
            if (!relf[i]) continue;
            snprintf(tb, sizeof tb, "__a%d_%d", base, i);
            em_emit_temp_release(eff[i], tb);
        }
        if (!isvoid) fprintf(g_em->out, "__res%d; })", base);
        else fputs("(void)0; })", g_em->out);
    } else {
        fputs("})", g_em->out);
    }
    for (int i = 0; i < call_e->argc; i++) free(eff[i]);
    free(eff);
    free(relf);
    if (pts) { for (int i = 0; i < npt; i++) free(pts[i]); free(pts); }
    free(ret);
}

/* Named-function lift (B9): a plain function name used as a value.
 * Builds a closure box whose env is an empty pad struct and whose
 * call thunk adapts the plain C signature to (env, args...). The
 * wrapper prototype goes to the proto stream and the definition to
 * the thunks stream (both assembled around the body stream). */
static void em_emit_named_fn_value(FuncDef *fn) {
    char *ft = em_fn_type_of_func(fn);
    em_emit_struct_for(ft);
    const char *ret = fn->ret_type ? fn->ret_type : "void";
    em_emit_struct_for(ret);
    for (int i = 0; i < fn->param_count; i++) em_emit_struct_for(fn->param_types[i]);
    char *fsuf = em_type_suffix(fn->name);
    {
        char key[1024];
        snprintf(key, sizeof key, "Envfn_%s", fsuf);
        if (!em_struct_seen(key)) {
            em_struct_mark(key);
            FILE *prev = em_switch(g_em->f_types);
            fprintf(g_em->out, "typedef struct Envfn_%s { int64_t _pad; } Envfn_%s;\n", fsuf, fsuf);
            fprintf(g_em->out, "static void ro_envrelfn_%s(void *p) { free(p); }\n", fsuf);
            g_em->out = prev;
        }
        char wkey[1024];
        snprintf(wkey, sizeof wkey, "ro_wrap_%s", fsuf);
        if (!em_struct_seen(wkey)) {
            em_struct_mark(wkey);
            FILE *prev = em_switch(g_em->f_proto);
            fprintf(g_em->out, "static %s ro_wrap_%s(void *", em_ctype(ret), fsuf);
            for (int i = 0; i < fn->param_count; i++)
                fprintf(g_em->out, ", %s", em_ctype(fn->param_types[i]));
            fputs(");\n", g_em->out);
            g_em->out = prev;
            prev = em_switch(g_em->f_thunks);
            fprintf(g_em->out, "static %s ro_wrap_%s(void *__envv", em_ctype(ret), fsuf);
            for (int i = 0; i < fn->param_count; i++)
                fprintf(g_em->out, ", %s a%d", em_ctype(fn->param_types[i]), i);
            fprintf(g_em->out, ") {\n    (void)__envv;\n    %sro_fn_%s(", strcmp(ret, "void") == 0 ? "" : "return ", fsuf);
            for (int i = 0; i < fn->param_count; i++)
                fprintf(g_em->out, "%sa%d", i ? ", " : "", i);
            fputs(");\n}\n", g_em->out);
            g_em->out = prev;
        }
    }
    char *cs = em_closure_struct_name(ft);
    int id = em_tmp();
    fprintf(g_em->out,
        "({ struct %s *__cl%d = xmalloc(sizeof(struct %s)); __cl%d->refcount = 1; "
        "__cl%d->env = xmalloc(sizeof(struct Envfn_%s)); "
        "__cl%d->call = ro_wrap_%s; __cl%d->release_env = ro_envrelfn_%s; __cl%d; })",
        cs, id, cs, id, id, fsuf, id, fsuf, id, fsuf, id);
    free(fsuf);
    free(cs);
    free(ft);
}

/* JSON tree construction from typed C values (json import). */
static int em_json_serializable_type(const char *t) {
    if (!t) return 0;
    if (strcmp(t, "unknown") == 0) return 1;
    if (ct_is_numeric(t) || strcmp(t, "bool") == 0 || strcmp(t, "string") == 0 ||
        strcmp(t, "code") == 0 || strcmp(t, "json") == 0) return 1;
    if (em_is_array_type(t)) {
        char *inner = ct_inner_type(t);
        int r = em_json_serializable_type(inner);
        free(inner);
        return r;
    }
    return 0;
}

static void em_emit_json_from_c(const char *cexpr, const char *t) {
    if (!t) { fputs("ro_json_new_null()", g_em->out); return; }
    if (strcmp(t, "json") == 0) {
        fprintf(g_em->out, "ro_json_clone_ref((RoJson *)(%s))", cexpr);
        return;
    }
    if (strcmp(t, "string") == 0 || strcmp(t, "code") == 0) {
        fprintf(g_em->out, "ro_json_new_string(%s)", cexpr);
        return;
    }
    if (strcmp(t, "bool") == 0) {
        fprintf(g_em->out, "ro_json_new_bool(%s)", cexpr);
        return;
    }
    if (ct_is_float_type(t)) {
        fprintf(g_em->out, "ro_json_new_float((double)(%s))", cexpr);
        return;
    }
    if (strcmp(t, "char") == 0) {
        fprintf(g_em->out, "ro_json_new_char((int64_t)(%s))", cexpr);
        return;
    }
    if (em_is_array_type(t)) {
        char *inner = ct_inner_type(t);
        char *sname = em_array_struct_name(t);
        em_emit_struct_for(t);
        int id = em_tmp();
        fprintf(g_em->out,
            "({ RoJson *__ja%d = ro_json_new_array(); struct %s *__av%d = (%s); "
            "for (int64_t __k%d = 0; __k%d < __av%d->count; __k%d++) ro_json_arr_push(__ja%d, ",
            id, sname, id, cexpr, id, id, id, id, id);
        {
            char elem[96];
            snprintf(elem, sizeof elem, "__av%d->elems[__k%d]", id, id);
            em_emit_json_from_c(elem, inner);
        }
        fprintf(g_em->out, "); __ja%d; })", id);
        free(inner);
        free(sname);
        return;
    }
    if (t[0] == 'u' && ct_is_int_type(t)) {
        fprintf(g_em->out, "ro_json_new_uint((uint64_t)(%s))", cexpr);
        return;
    }
    fprintf(g_em->out, "ro_json_new_int((int64_t)(%s))", cexpr);
}

static void em_emit_json_tree_of(Expr *e) {
    char *t = em_infer_type(e);
    if (strcmp(t, "json") == 0) {
        fputs("ro_json_clone_ref((RoJson *)(", g_em->out);
        em_expr(e, "json");
        fputs("))", g_em->out);
        free(t);
        return;
    }
    if (em_is_array_type(t)) {
        char *inner = ct_inner_type(t);
        char *sname = em_array_struct_name(t);
        em_emit_struct_for(t);
        int id = em_tmp();
        fprintf(g_em->out,
            "({ RoJson *__ja%d = ro_json_new_array(); struct %s *__av%d = (",
            id, sname, id);
        em_expr(e, t);
        fprintf(g_em->out,
            "); for (int64_t __k%d = 0; __k%d < __av%d->count; __k%d++) ro_json_arr_push(__ja%d, ",
            id, id, id, id, id);
        {
            char elem[96];
            snprintf(elem, sizeof elem, "__av%d->elems[__k%d]", id, id);
            em_emit_json_from_c(elem, inner);
        }
        fprintf(g_em->out, "); __ja%d; })", id);
        free(inner);
        free(sname);
        free(t);
        return;
    }
    if (strcmp(t, "string") == 0 || strcmp(t, "code") == 0) {
        fputs("ro_json_new_string((", g_em->out);
        em_expr(e, "string");
        fputs("))", g_em->out);
    } else if (strcmp(t, "bool") == 0) {
        fputs("ro_json_new_bool((", g_em->out);
        em_expr(e, "bool");
        fputs("))", g_em->out);
    } else if (ct_is_float_type(t)) {
        fputs("ro_json_new_float((double)(", g_em->out);
        em_expr(e, t);
        fputs("))", g_em->out);
    } else if (strcmp(t, "char") == 0) {
        fputs("ro_json_new_char((int64_t)(", g_em->out);
        em_expr(e, "char");
        fputs("))", g_em->out);
    } else if (t[0] == 'u' && ct_is_int_type(t)) {
        fputs("ro_json_new_uint((uint64_t)(", g_em->out);
        em_expr(e, t);
        fputs("))", g_em->out);
    } else if (ct_is_int_type(t) || strcmp(t, "unknown") == 0) {
        fputs("ro_json_new_int((int64_t)(", g_em->out);
        em_expr(e, t);
        fputs("))", g_em->out);
    } else {
        fputs("ro_json_new_null()", g_em->out);
    }
    free(t);
}

/* Concurrency codegen helpers (thread/multiproc/asyncio import). */
static void em_emit_box_c(const char *cexpr, const char *t) {
    if (!t || strcmp(t, "void") == 0) {
        fprintf(g_em->out, "ro_int(0)");
        return;
    }
    if (strcmp(t, "string") == 0 || strcmp(t, "code") == 0) {
        fprintf(g_em->out, "ro_str(%s)", cexpr);
        return;
    }
    if (strcmp(t, "bool") == 0) {
        fprintf(g_em->out, "ro_bool(%s)", cexpr);
        return;
    }
    if (ct_is_float_type(t)) {
        fprintf(g_em->out, "ro_flt((double)(%s))", cexpr);
        return;
    }
    if (strcmp(t, "char") == 0) {
        fprintf(g_em->out, "ro_chr((int64_t)(%s))", cexpr);
        return;
    }
    if (strcmp(t, "map") == 0) {
        fprintf(g_em->out, "ro_box_map((RoMap *)(%s))", cexpr);
        return;
    }
    if (strcmp(t, "table") == 0) {
        fprintf(g_em->out, "ro_box_table((RoData *)(%s))", cexpr);
        return;
    }
    if (strcmp(t, "response") == 0) {
        fprintf(g_em->out, "ro_box_response((RoResponse *)(%s))", cexpr);
        return;
    }
    if (strcmp(t, "json") == 0) {
        fprintf(g_em->out, "ro_box_json((RoJson *)(%s))", cexpr);
        return;
    }
    if (strcmp(t, "job") == 0 || strcmp(t, "lock") == 0 || strcmp(t, "event") == 0 ||
        strcmp(t, "semaphore") == 0 || strcmp(t, "condition") == 0 ||
        strcmp(t, "barrier") == 0 || strcmp(t, "queue") == 0 || strcmp(t, "shared") == 0) {
        const char *bf = strcmp(t, "job") == 0 ? "ro_box_job" :
                         strcmp(t, "lock") == 0 ? "ro_box_lock" :
                         strcmp(t, "event") == 0 ? "ro_box_event" :
                         strcmp(t, "semaphore") == 0 ? "ro_box_sem" :
                         strcmp(t, "condition") == 0 ? "ro_box_cond" :
                         strcmp(t, "barrier") == 0 ? "ro_box_barrier" :
                         strcmp(t, "queue") == 0 ? "ro_box_queue" : "ro_box_shared";
        fprintf(g_em->out, "%s(%s)", bf, cexpr);
        return;
    }
    if (strcmp(t, "hasher") == 0) {
        fprintf(g_em->out, "ro_box_hasher((RoHash *)(%s))", cexpr);
        return;
    }
    if (em_is_array_type(t)) {
        char *s = em_array_struct_name(t);
        em_emit_struct_for(t);
        fprintf(g_em->out, "ro_box_%s(%s)", s, cexpr);
        free(s);
        return;
    }
    if (em_is_result_type(t)) {
        char *s = em_result_struct_name(t);
        em_emit_struct_for(t);
        fprintf(g_em->out, "ro_box_%s(%s)", s, cexpr);
        free(s);
        return;
    }
    if (find_enum_fwd(t)) {
        fprintf(g_em->out, "ro_box_Enum_%s(%s)", em_type_suffix(t), cexpr);
        return;
    }
    if (em_is_fn_type(t)) {
        char *s = em_closure_struct_name(t);
        em_emit_struct_for(t);
        fprintf(g_em->out, "ro_box_%s(%s)", s, cexpr);
        free(s);
        return;
    }
    if (find_class(t)) {
        fprintf(g_em->out, "ro_box_Class_%s(%s)", em_type_suffix(t), cexpr);
        return;
    }
    if (t[0] == 'u' && ct_is_int_type(t)) {
        fprintf(g_em->out, "ro_uint((uint64_t)(%s))", cexpr);
        return;
    }
    fprintf(g_em->out, "ro_int((int64_t)(%s))", cexpr);
}

static void em_emit_roval_to_typed(const char *cexpr, const char *ret) {
    if (!ret || strcmp(ret, "void") == 0) {
        fputs("0", g_em->out);
        return;
    }
    if (ct_is_int_type(ret) || strcmp(ret, "char") == 0 || strcmp(ret, "bool") == 0) {
        fprintf(g_em->out, "(%s)((%s).i)", em_ctype(ret), cexpr);
        return;
    }
    if (ct_is_float_type(ret)) {
        fprintf(g_em->out, "(%s)((%s).f)", em_ctype(ret), cexpr);
        return;
    }
    if (strcmp(ret, "string") == 0 || strcmp(ret, "code") == 0) {
        fprintf(g_em->out, "(%s).s", cexpr);
        return;
    }
    if (em_is_result_type(ret)) {
        char *s = em_result_struct_name(ret);
        em_emit_struct_for(ret);
        fprintf(g_em->out, "(*(struct %s *)(%s).ptr)", s, cexpr);
        free(s);
        return;
    }
    fprintf(g_em->out, "(%s)((%s).ptr)", em_ctype(ret), cexpr);
}

static void em_emit_json_to_typed(const char *jexpr, const char *ret) {
    if (!ret || strcmp(ret, "void") == 0) {
        fputs("0", g_em->out);
        return;
    }
    if (ct_is_int_type(ret)) {
        fprintf(g_em->out, "(%s)ro_json_as_i64((RoJson *)(%s))", em_ctype(ret), jexpr);
        return;
    }
    if (strcmp(ret, "char") == 0) {
        fprintf(g_em->out, "(%s)ro_json_as_char((RoJson *)(%s))", em_ctype(ret), jexpr);
        return;
    }
    if (ct_is_float_type(ret)) {
        fprintf(g_em->out, "(%s)ro_json_as_f64((RoJson *)(%s))", em_ctype(ret), jexpr);
        return;
    }
    if (strcmp(ret, "bool") == 0) {
        fprintf(g_em->out, "(%s)ro_json_as_bool((RoJson *)(%s))", em_ctype(ret), jexpr);
        return;
    }
    if (strcmp(ret, "string") == 0 || strcmp(ret, "code") == 0) {
        fprintf(g_em->out, "ro_json_as_string((RoJson *)(%s))", jexpr);
        return;
    }
    if (strcmp(ret, "json") == 0) {
        fprintf(g_em->out, "ro_json_clone_ref((RoJson *)(%s))", jexpr);
        return;
    }
    if (em_is_array_type(ret)) {
        char *inner = ct_inner_type(ret);
        char *sname = em_array_struct_name(ret);
        em_emit_struct_for(ret);
        int id = em_tmp();
        fprintf(g_em->out,
            "({ RoJson *__jj%d = (RoJson *)(%s); "
            "if (!__jj%d || __jj%d->kind != 5) { char __jb%d[128]; "
            "snprintf(__jb%d, sizeof __jb%d, \"expected a json array but got json %%s\", ro_json_kind_name(__jj%d ? __jj%d->kind : 0)); "
            "ro_json_die(\"type\", __jb%d); } "
            "struct %s *__na%d = xmalloc(sizeof(struct %s)); __na%d->count = __jj%d->count; __na%d->cap = __jj%d->count; __na%d->refcount = 1; "
            "__na%d->elems = xmalloc(sizeof(%s) * (size_t)(__jj%d->count > 0 ? __jj%d->count : 1)); "
            "for (int64_t __kk%d = 0; __kk%d < __jj%d->count; __kk%d++) __na%d->elems[__kk%d] = ",
            id, jexpr, id, id, id, id, id, id, id, id,
            sname, id, sname, id, id, id, id, id, id, em_ctype(inner), id, id, id, id, id, id);
        {
            char elem[96];
            snprintf(elem, sizeof elem, "__jj%d->items[__kk%d]", id, id);
            em_emit_json_to_typed(elem, inner);
        }
        fprintf(g_em->out, "; __na%d; })", id);
        free(inner);
        free(sname);
        return;
    }
    fputs("0", g_em->out);
}

static void em_emit_release_jobargs(FuncDef *fn) {
    for (int i = 0; i < fn->param_count; i++) {
        const char *pt = fn->param_types[i];
        if (!em_is_owned_type(pt)) continue;
        char buf[96];
        snprintf(buf, sizeof buf, "__ja->a%d", i);
        char *rel = em_release_call(pt, buf);
        if (rel) {
            fprintf(g_em->out, "%s; ", rel);
            free(rel);
        }
    }
}

/* Job entry definitions are registered at launch sites (which emit
 * the args struct + prototype into the proto stream) and defined
 * after all bodies and lambdas (em_flush_job_entries), so the
 * target function's prototype is already visible. */
typedef struct {
    char *fn_name;
    int kind;
    int id;
} EmJobEntry;
static EmJobEntry g_em_job_entries[1024];
static int g_em_job_entry_count;

static int em_emit_job_entry(FuncDef *fn, int kind) {
    int id = em_tmp();
    const char *ret = fn->ret_type ? fn->ret_type : "void";
    (void)ret;
    em_ensure_func_prototype(fn);
    for (int i = 0; i < fn->param_count; i++) em_emit_struct_for(fn->param_types[i]);
    if (g_em_job_entry_count < 1024) {
        g_em_job_entries[g_em_job_entry_count].fn_name = xstrdup(fn->name);
        g_em_job_entries[g_em_job_entry_count].kind = kind;
        g_em_job_entries[g_em_job_entry_count].id = id;
        g_em_job_entry_count++;
    }
    {
        FILE *prev = em_switch(g_em->f_proto);
        fprintf(g_em->out, "typedef struct RoJobArgs%d {\n    RoJob *box;\n    int64_t delay_ms;\n", id);
        for (int i = 0; i < fn->param_count; i++)
            fprintf(g_em->out, "    %s a%d;\n", em_ctype(fn->param_types[i]), i);
        fprintf(g_em->out, "} RoJobArgs%d;\n", id);
        fprintf(g_em->out, "static void *ro_job_entry%d(void *__p);\n", id);
        g_em->out = prev;
    }
    return id;
}

static void em_emit_job_entry_def(FuncDef *fn, int kind, int id) {
    const char *ret = fn->ret_type ? fn->ret_type : "void";
    char *fsuf = em_type_suffix(fn->name);
    em_emit_struct_for(ret);
    for (int i = 0; i < fn->param_count; i++) em_emit_struct_for(fn->param_types[i]);
    fprintf(g_em->out, "static void *ro_job_entry%d(void *__p) {\n", id);
    fprintf(g_em->out, "    RoJobArgs%d *__ja = (RoJobArgs%d *)__p;\n", id, id);
    fprintf(g_em->out, "    RoJob *__box = __ja->box;\n");
    fprintf(g_em->out, "    ro_conc_cur = __box; ro_conc_jb_on = 1; if (setjmp(ro_conc_jb)) { ro_job_finish_done(__box); ");
    em_emit_release_jobargs(fn);
    fprintf(g_em->out, "free(__ja); return NULL; }\n");
    if (kind == CONC_K_TIMER)
        fprintf(g_em->out, "    if (__ja->delay_ms > 0) ro_job_sleep_ms(__ja->delay_ms);\n");
    if (strcmp(ret, "void") == 0) {
        fprintf(g_em->out, "    ro_fn_%s(", fsuf);
    } else {
        fprintf(g_em->out, "    %s __res%d = ro_fn_%s(", em_ctype(ret), id, fsuf);
    }
    for (int i = 0; i < fn->param_count; i++) {
        if (i) fputs(", ", g_em->out);
        fprintf(g_em->out, "__ja->a%d", i);
    }
    if (strcmp(ret, "void") == 0) {
        fputs(");\n", g_em->out);
    } else {
        fputs(");\n", g_em->out);
    }
    if (kind == CONC_K_PROCESS) {
        if (strcmp(ret, "void") == 0) {
            fprintf(g_em->out, "    char *__txt%d = ro_json_serialize(ro_json_new_null(), 0);\n", id);
        } else {
            fprintf(g_em->out, "    RoJson *__jj%d = ", id);
            {
                char resbuf[64];
                snprintf(resbuf, sizeof resbuf, "__res%d", id);
                em_emit_json_from_c(resbuf, ret);
            }
            fprintf(g_em->out, ";\n    char *__txt%d = ro_json_serialize(__jj%d, 0);\n    ro_json_release(__jj%d);\n",
                    id, id, id);
        }
        fprintf(g_em->out, "    ro_job_write_frame(__box->write_fd, __txt%d);\n", id);
        fprintf(g_em->out, "    free(__txt%d);\n", id);
        em_emit_release_jobargs(fn);
        fprintf(g_em->out, "    free(__ja);\n    fflush(NULL);\n    _exit(0);\n");
    } else {
        if (strcmp(ret, "void") == 0) {
            fprintf(g_em->out, "    ro_job_finish_done(__box);\n");
        } else {
            char resbuf[64];
            snprintf(resbuf, sizeof resbuf, "__res%d", id);
            fputs("    ro_job_finish_result(__box, ", g_em->out);
            em_emit_box_c(resbuf, ret);
            fputs(");\n", g_em->out);
        }
        em_emit_release_jobargs(fn);
        fprintf(g_em->out, "    free(__ja);\n    return NULL;\n");
    }
    fputs("}\n", g_em->out);
    free(fsuf);
}

static void em_flush_job_entries(void) {
    for (int i = 0; i < g_em_job_entry_count; i++) {
        FuncDef *fn = find_function(g_em_job_entries[i].fn_name);
        if (!fn) continue;
        em_emit_job_entry_def(fn, g_em_job_entries[i].kind, g_em_job_entries[i].id);
    }
}


static int em_try_fast_print(Expr *e, const char *out, int newline);

static void em_expr_raw(Expr *e, const char *expected) {
    switch (e->kind) {
        case EX_INT: fprintf(g_em->out, "%lldLL", (long long)e->int_val); return;
        case EX_FLOAT: {
            if (isnan(e->float_val)) { fputs("(0.0/0.0)", g_em->out); return; }
            if (isinf(e->float_val)) { fputs(e->float_val > 0 ? "(1e9999)" : "(-1e9999)", g_em->out); return; }
            char fb[64];
            snprintf(fb, sizeof fb, "%.17g", e->float_val);
            fputs(fb, g_em->out);
            /* integer-valued doubles must keep a decimal point so the
             * C literal is a double (-0.0 keeps its signbit) */
            if (!strchr(fb, '.') && !strchr(fb, 'e') && !strchr(fb, 'E')) fputs(".0", g_em->out);
            return;
        }
        case EX_STRING: fputs("ro_str_box_intern(", g_em->out); em_c_string(e->str_val ? e->str_val : ""); fputs(")", g_em->out); return;
        case EX_BOOL: fputs(e->bool_val ? "1" : "0", g_em->out); return;
        case EX_CHAR: fprintf(g_em->out, "%lldLL", (long long)e->int_val); return;
        case EX_MAPSTRING: {
            int id = em_tmp();
            fprintf(g_em->out, "({ RoMap *__m%d = ro_make_map(); __m%d->is_command = 1; ", id, id);
            for (int i = 0; i < e->argc; i++) {
                fprintf(g_em->out, "ro_map_put(__m%d, ro_str_box_intern(\"%d\"), ", id, i);
                em_boxed(e->args[i]);
                fputs("); ", g_em->out);
            }
            fprintf(g_em->out, "__m%d; })", id);
            return;
        }
        case EX_COLORMOD: {
            const ColorgirlVar *cg = colorgirl_find(e->name);
            char buf[16];
            snprintf(buf, sizeof buf, "\033[%sm", cg && cg->neon ? cg->neon : (cg ? cg->code : "0"));
            fputs("ro_str_box_intern(", g_em->out); em_c_string(buf); fputs(")", g_em->out);
            return;
        }
        case EX_VAR: {
            if (!em_var_type(e->name) && g_em->prog && g_em->prog->imported_colorgirl) {
                const ColorgirlVar *cg = colorgirl_find(e->name);
                if (cg) {
                    char buf[16];
                    snprintf(buf, sizeof buf, "\033[%sm", cg->code);
                    fputs("ro_str_box_intern(", g_em->out); em_c_string(buf); fputs(")", g_em->out);
                    return;
                }
            }
            if (e->type_arg_count > 0) {
                FuncDef *gfn = find_function(e->name);
                if (gfn && !gfn->is_method && gfn->type_param_count > 0 &&
                    e->type_arg_count == gfn->type_param_count) {
                    FuncDef *clone = instantiate_func_with_args(gfn, e->type_args,
                                                                e->type_arg_count);
                    em_ensure_func_prototype(clone);
                    em_emit_named_fn_value(clone);
                    return;
                }
            }
            if (!em_var_type(e->name)) {
                FuncDef *fn = find_function(e->name);
                if (fn && !fn->is_method && fn->type_param_count == 0) { em_emit_named_fn_value(fn); return; }
            }
            {
                /* Generic closure var used as a concrete fn value:
                 * convert the GenCl box to a concrete closure box. */
                const char *gorig = em_var_gen_origin(e->name);
                if (gorig && expected && em_is_fn_type(expected) &&
                    !em_type_is_generic_fn(expected)) {
                    FuncDef *tmpl = find_function(gorig);
                    char **hpts = NULL;
                    int hnpt = 0;
                    char *hret = NULL;
                    if (tmpl && em_fn_sig_parse(expected, &hpts, &hnpt, &hret)) {
                        int save_np = tmpl->type_param_count;
                        char **gargs = em_infer_generic(tmpl->param_types, tmpl->param_count,
                                                        hpts, hnpt, tmpl->type_params,
                                                        save_np, tmpl->name);
                        if (gargs) {
                            FuncDef *clone = instantiate_lambda_subst(tmpl, tmpl->type_params,
                                                                      gargs, save_np, 1);
                            for (int i = 0; i < save_np; i++) free(gargs[i]);
                            free(gargs);
                            if (clone) {
                                em_ensure_func_prototype(clone);
                                em_emit_struct_for(expected);
                                em_emit_gencl_struct(gorig);
                                char *cs = em_closure_struct_name(expected);
                                char *fsuf = em_type_suffix(clone->name);
                                int cid = em_tmp();
                                fprintf(g_em->out,
                                    "({ struct %s *__c%d = xmalloc(sizeof(struct %s)); __c%d->refcount = 1; "
                                    "__c%d->env = v_%s->env; __c%d->release_env = ro_envrel_%s; "
                                    "__c%d->call = ro_fn_%s; __c%d; })",
                                    cs, cid, cs, cid, cid, e->name, cid, gorig, cid, fsuf, cid);
                                free(cs);
                                free(fsuf);
                                if (hpts) { for (int i = 0; i < hnpt; i++) free(hpts[i]); free(hpts); }
                                free(hret);
                                return;
                            }
                        }
                    }
                    if (hpts) { for (int i = 0; i < hnpt; i++) free(hpts[i]); free(hpts); }
                    free(hret);
                }
            }
            if (em_var_is_rowval(e->name)) {
                if (!expected || strcmp(expected, "unknown") == 0)
                    fprintf(g_em->out, "v_%s", e->name);
                else if (ct_is_float_type(expected))
                    fprintf(g_em->out, "(v_%s.f)", e->name);
                else if (strcmp(expected, "string") == 0)
                    fprintf(g_em->out, "(v_%s.s)", e->name);
                else
                    fprintf(g_em->out, "(v_%s.i)", e->name);
                return;
            }
            fprintf(g_em->out, "v_%s", e->name);
            return;
        }
        case EX_UNARY: {
            if (e->op == T_BANG) {
                fputs("(!(", g_em->out);
                em_truthy(e->left);
                fputs("))", g_em->out);
            } else {
                char *ut = em_infer_type(e->left);
                int narrow = ut && (strcmp(ut, "i8") == 0 || strcmp(ut, "i16") == 0 ||
                                     strcmp(ut, "i32") == 0 || strcmp(ut, "u8") == 0 ||
                                     strcmp(ut, "u16") == 0 || strcmp(ut, "u32") == 0);
                fputs(e->op == T_BITNOT ? "(~(" : "(-(", g_em->out);
                if (narrow) fprintf(g_em->out, "(%s)(", ut[0] == 'u' ? "uint64_t" : "int64_t");
                em_expr(e->left, narrow ? ut : NULL);
                if (narrow) fputc(')', g_em->out);
                fputs("))", g_em->out);
                free(ut);
            }
            return;
        }
        case EX_BINARY: {
            char *lt = em_infer_type(e->left);
            char *rt = em_infer_type(e->right);
            if (strcmp(lt, "json") == 0 && strcmp(rt, "json") == 0) {
                if (e->op == T_EQEQ || e->op == T_NEQ) {
                    fputs("ro_json_equal((RoJson *)(", g_em->out);
                    em_expr(e->left, "json");
                    fputs("), (RoJson *)(", g_em->out);
                    em_expr(e->right, "json");
                    fprintf(g_em->out, ")) %s 1", e->op == T_EQEQ ? "==" : "!=");
                    return;
                }
                if (e->op == T_LT || e->op == T_LE || e->op == T_GT || e->op == T_GE) {
                    const char *cop = e->op == T_LT ? "<" : e->op == T_LE ? "<=" :
                                      e->op == T_GT ? ">" : ">=";
                    fprintf(g_em->out, "(ro_json_cmp((RoJson *)(");
                    em_expr(e->left, "json");
                    fputs("), (RoJson *)(", g_em->out);
                    em_expr(e->right, "json");
                    fprintf(g_em->out, ")) %s 0)", cop);
                    return;
                }
                fputs("0", g_em->out);
                return;
            }
            if (strcmp(lt, "json") == 0) { free(lt); lt = xstrdup(rt); }
            if (strcmp(rt, "json") == 0) { free(rt); rt = xstrdup(lt); }
            int lstr = strcmp(lt, "string") == 0, rstr = strcmp(rt, "string") == 0;
            /* SQL row variables print/compare as strings against string operands. */
            if (!lstr && rstr && e->left->kind == EX_VAR && em_var_is_rowval(e->left->name)) lstr = 1;
            if (!rstr && lstr && e->right->kind == EX_VAR && em_var_is_rowval(e->right->name)) rstr = 1;
            if (e->op == T_PLUS && lstr && rstr) {
                if (em_is_owned_temp(e->left) || em_is_owned_temp(e->right)) {
                    int id = em_tmp();
                    char tb[64];
                    fprintf(g_em->out, "({ char *__l%d = ", id);
                    em_expr(e->left, "string");
                    fprintf(g_em->out, "; char *__r%d = ", id);
                    em_expr(e->right, "string");
                    fprintf(g_em->out, "; char *__res%d = ro_strcat(__l%d, __r%d); ", id, id, id);
                    if (em_is_owned_temp(e->left)) {
                        snprintf(tb, sizeof tb, "__l%d", id);
                        em_emit_temp_release("string", tb);
                    }
                    if (em_is_owned_temp(e->right)) {
                        snprintf(tb, sizeof tb, "__r%d", id);
                        em_emit_temp_release("string", tb);
                    }
                    fprintf(g_em->out, "__res%d; })", id);
                    return;
                }
                fputs("ro_strcat(", g_em->out);
                em_expr(e->left, "string");
                fputs(", ", g_em->out);
                em_expr(e->right, "string");
                fputc(')', g_em->out);
                return;
            }
            if (lstr && rstr) {
                const char *cop = e->op == T_EQEQ ? "==" : e->op == T_NEQ ? "!=" :
                                  e->op == T_LT ? "<" : e->op == T_LE ? "<=" :
                                  e->op == T_GT ? ">" : ">=";
                if (em_is_owned_temp(e->left) || em_is_owned_temp(e->right)) {
                    int id = em_tmp();
                    char tb[64];
                    fprintf(g_em->out, "({ char *__l%d = ", id);
                    em_expr(e->left, "string");
                    fprintf(g_em->out, "; char *__r%d = ", id);
                    em_expr(e->right, "string");
                    fprintf(g_em->out, "; int __cmp%d = strcmp(__l%d, __r%d); ", id, id, id);
                    if (em_is_owned_temp(e->left)) {
                        snprintf(tb, sizeof tb, "__l%d", id);
                        em_emit_temp_release("string", tb);
                    }
                    if (em_is_owned_temp(e->right)) {
                        snprintf(tb, sizeof tb, "__r%d", id);
                        em_emit_temp_release("string", tb);
                    }
                    fprintf(g_em->out, "__cmp%d %s 0; })", id, cop);
                    return;
                }
                fprintf(g_em->out, "(strcmp(");
                em_expr(e->left, "string");
                fputs(", ", g_em->out);
                em_expr(e->right, "string");
                fprintf(g_em->out, ") %s 0)", cop);
                return;
            }
            if ((e->op == T_EQEQ || e->op == T_NEQ) && find_enum_fwd(lt) && strcmp(lt, rt) == 0) {
                if (em_is_owned_temp(e->left) || em_is_owned_temp(e->right)) {
                    int id = em_tmp();
                    char tb[64];
                    fprintf(g_em->out, "({ %s __l%d = ", em_ctype(lt), id);
                    em_expr(e->left, lt);
                    fprintf(g_em->out, "; %s __r%d = ", em_ctype(rt), id);
                    em_expr(e->right, rt);
                    fprintf(g_em->out, "; int __eq%d = ro_enum_eq_%s(__l%d, __r%d); ",
                            id, em_type_suffix(lt), id, id);
                    if (em_is_owned_temp(e->left)) {
                        snprintf(tb, sizeof tb, "__l%d", id);
                        em_emit_temp_release(lt, tb);
                    }
                    if (em_is_owned_temp(e->right)) {
                        snprintf(tb, sizeof tb, "__r%d", id);
                        em_emit_temp_release(rt, tb);
                    }
                    fprintf(g_em->out, "__eq%d %s 1; })", id, e->op == T_EQEQ ? "==" : "!=");
                    return;
                }
                fprintf(g_em->out, "ro_enum_eq_%s(", em_type_suffix(lt));
                em_expr(e->left, lt);
                fputs(", ", g_em->out);
                em_expr(e->right, rt);
                fprintf(g_em->out, ") %s 1", e->op == T_EQEQ ? "==" : "!=");
                return;
            }
            if ((e->op == T_EQEQ || e->op == T_NEQ) &&
                em_is_fn_type(lt) && strcmp(lt, rt) == 0) {
                if (em_is_owned_temp(e->left) || em_is_owned_temp(e->right)) {
                    int id = em_tmp();
                    char tb[64];
                    fprintf(g_em->out, "({ %s __l%d = ", em_ctype(lt), id);
                    em_expr(e->left, lt);
                    fprintf(g_em->out, "; %s __r%d = ", em_ctype(rt), id);
                    em_expr(e->right, rt);
                    fprintf(g_em->out, "; int __eq%d = (__l%d %s __r%d); ",
                            id, id, e->op == T_EQEQ ? "==" : "!=", id);
                    if (em_is_owned_temp(e->left)) {
                        snprintf(tb, sizeof tb, "__l%d", id);
                        em_emit_temp_release(lt, tb);
                    }
                    if (em_is_owned_temp(e->right)) {
                        snprintf(tb, sizeof tb, "__r%d", id);
                        em_emit_temp_release(rt, tb);
                    }
                    fprintf(g_em->out, "__eq%d; })", id);
                    return;
                }
                fputc('(', g_em->out);
                em_expr(e->left, lt);
                fprintf(g_em->out, " %s ", e->op == T_EQEQ ? "==" : "!=");
                em_expr(e->right, rt);
                fputc(')', g_em->out);
                return;
            }
            if (e->op == T_ANDAND || e->op == T_OROR) {
                fputc('(', g_em->out);
                em_truthy(e->left);
                fprintf(g_em->out, " %s ", e->op == T_ANDAND ? "&&" : "||");
                em_truthy(e->right);
                fputc(')', g_em->out);
                return;
            }
            if (e->op == T_SHL || e->op == T_SHR) {
                const char *lprom = ct_promote(lt, lt);
                int luns = lprom[0] == 'u';
                const char *cast64 = (e->op == T_SHL || luns) ? "uint64_t" : "int64_t";
                fprintf(g_em->out, "(%s)(", em_ctype(lprom));
                fprintf(g_em->out, "(%s)(", cast64);
                em_expr(e->left, lprom);
                fprintf(g_em->out, ") %s ((uint64_t)(", e->op == T_SHL ? "<<" : ">>");
                em_expr(e->right, "i64");
                fputs(" & 63))", g_em->out);
                fputc(')', g_em->out);
                return;
            }
            int is_float = ct_is_float_type(lt) || ct_is_float_type(rt);
            int both_f32 = ct_is_float_type(lt) && strcmp(lt, "f32") == 0 &&
                           ct_is_float_type(rt) && strcmp(rt, "f32") == 0;
            const char *prom = ct_promote(lt, rt);
            int puns = prom[0] == 'u';
            (void)both_f32;
            if (e->op == T_SLASH) {
                fputs(is_float ? "ro_div_f64(" : (puns ? "ro_div_u64(" : "ro_div_i64("), g_em->out);
                em_expr(e->left, is_float ? "f64" : prom);
                fputs(", ", g_em->out);
                em_expr(e->right, is_float ? "f64" : prom);
                fputc(')', g_em->out);
                return;
            }
            if (e->op == T_PERCENT) {
                fputs(is_float ? "ro_mod_f64(" : (puns ? "ro_mod_u64(" : "ro_mod_i64("), g_em->out);
                em_expr(e->left, is_float ? "f64" : prom);
                fputs(", ", g_em->out);
                em_expr(e->right, is_float ? "f64" : prom);
                fputc(')', g_em->out);
                return;
            }
            /* Compute in the promoted type, then truncate back to it
             * (C promotes small integers to int, which would lose
             * the RoLang width otherwise). Narrow integers are widened
             * to 64 bits first (after conversion to the promoted type,
             * preserving mixed-sign equality) so i32 arithmetic cannot
             * overflow signed int before the truncating cast. */
            {
                const char *rw = prom;
                if (is_float && both_f32) rw = "f32";
                int narrow = !is_float && strcmp(prom, "i64") != 0 && strcmp(prom, "u64") != 0;
                fprintf(g_em->out, "(%s)(", em_ctype(rw));
                if (narrow) fprintf(g_em->out, "(%s)(", puns ? "uint64_t" : "int64_t");
                em_expr(e->left, is_float ? (both_f32 ? "f32" : "f64") : prom);
                if (narrow) fputc(')', g_em->out);
                fprintf(g_em->out, " %s ", em_binary_op(e->op));
                if (narrow) fprintf(g_em->out, "(%s)(", puns ? "uint64_t" : "int64_t");
                em_expr(e->right, is_float ? (both_f32 ? "f32" : "f64") : prom);
                if (narrow) fputc(')', g_em->out);
                fputs(")", g_em->out);
            }
            return;
        }
        case EX_JSONLIT: {
            int id = em_tmp();
            int is_obj = (e->op == T_LBRACE);
            fprintf(g_em->out, "({ RoJson *__j%d = ro_json_new_%s(); ",
                    id, is_obj ? "object" : "array");
            for (int i = 0; i < e->argc; i++) {
                if (is_obj) {
                    fputs("ro_json_obj_put(__j", g_em->out);
                    fprintf(g_em->out, "%d, \"", id);
                    for (const char *kp = e->json_keys[i]; *kp; kp++) {
                        unsigned char kc = (unsigned char)*kp;
                        if (kc == '"' || kc == '\\') { fputc('\\', g_em->out); fputc((char)kc, g_em->out); }
                        else if (kc == '\n') fputs("\\n", g_em->out);
                        else if (kc == '\r') fputs("\\r", g_em->out);
                        else if (kc == '\t') fputs("\\t", g_em->out);
                        else if (kc < 0x20) fprintf(g_em->out, "\\u%04x", kc);
                        else fputc((char)kc, g_em->out);
                    }
                    fputs("\", ", g_em->out);
                } else {
                    fprintf(g_em->out, "ro_json_arr_push(__j%d, ", id);
                }
                em_emit_json_tree_of(e->args[i]);
                fputs("); ", g_em->out);
            }
            fprintf(g_em->out, "__j%d; })", id);
            return;
        }
        case EX_ARRAY: {
            char *want_type = NULL;
            char *elem_type = NULL;
            const char *sname;
            int id;
            if (expected && em_is_array_type(expected)) {
                want_type = xstrdup(expected);
                elem_type = ct_inner_type(want_type);
            } else {
                want_type = em_infer_type(e);
                elem_type = ct_inner_type(want_type);
            }
            em_emit_struct_for(want_type);
            sname = em_array_struct_name(want_type);
            id = em_tmp();
            fprintf(g_em->out,
                "({ struct %s *__a%d = xmalloc(sizeof(struct %s)); __a%d->count = %d; __a%d->cap = %d; __a%d->refcount = 1; __a%d->elems = xmalloc(sizeof(%s) * (%d > 0 ? %d : 1)); ",
                sname, id, sname, id, (int)e->argc, id, (int)e->argc, id, id,
                em_ctype(elem_type), (int)e->argc, (int)e->argc);
            for (int i = 0; i < e->argc; i++) {
                fprintf(g_em->out, "__a%d->elems[%d] = ", id, i);
                em_expr(e->args[i], elem_type);
                /* alias element: the array takes its own reference */
                if (em_is_owned_type(elem_type) &&
                    ((e->args[i]->kind == EX_VAR || e->args[i]->kind == EX_FIELD ||
                     e->args[i]->kind == EX_INDEX) && !em_produces_owned(e->args[i]))) {
                    if (em_is_result_type(elem_type)) {
                        char *sn = em_result_struct_name(elem_type);
                        fprintf(g_em->out, "; ro_retain_%s(&__a%d->elems[%d])", sn, id, i);
                        free(sn);
                    } else {
                        char eb[80];
                        snprintf(eb, sizeof eb, "__a%d->elems[%d]", id, i);
                        char *rc = em_retain_call(elem_type, eb);
                        if (rc) { fprintf(g_em->out, "; %s", rc); free(rc); }
                    }
                }
                fputs("; ", g_em->out);
            }
            fprintf(g_em->out, "__a%d; })", id);
            return;
        }
        case EX_SLICE: {
            char *bt = em_infer_type(e->left);
            int id = em_tmp();
            if ((strcmp(bt, "string") == 0 || strcmp(bt, "code") == 0)) {
                fprintf(g_em->out, "({ char *__s%d = ", id);
                em_expr(e->left, "string");
                fprintf(g_em->out, "; int64_t __a%d = ", id);
                if (e->has_start && e->right) em_expr(e->right, "i64");
                else fputs("0", g_em->out);
                fprintf(g_em->out, "; int64_t __b%d = ", id);
                if (e->left2) {
                    em_expr(e->left2, "i64");
                    if (e->inclusive) fputs(" + 1", g_em->out);
                } else {
                    fprintf(g_em->out, "ro_str_cplen(__s%d)", id);
                }
                fprintf(g_em->out, "; ro_str_slice(__s%d, __a%d, __b%d); })", id, id, id);
                return;
            }
            /* array slice: copy [a..b) into a fresh array */
            {
                char *elem = em_is_array_type(bt) ? ct_inner_type(bt) : xstrdup("unknown");
                em_emit_struct_for(bt);
                fprintf(g_em->out, "({ struct %s *__sa%d = ", em_array_struct_name(bt), id);
                em_expr(e->left, bt);
                fprintf(g_em->out, "; int64_t __a%d = ", id);
                if (e->has_start && e->right) em_expr(e->right, "i64");
                else fputs("0", g_em->out);
                fprintf(g_em->out, "; int64_t __b%d = ", id);
                if (e->left2) {
                    em_expr(e->left2, "i64");
                    if (e->inclusive) fputs(" + 1", g_em->out);
                } else {
                    fprintf(g_em->out, "__sa%d->count", id);
                }
                {
                    const char *san = em_array_struct_name(bt);
                    const char *ect = em_ctype(elem);
                    fprintf(g_em->out, "; if (__a%d < 0 || __b%d < __a%d || __b%d > __sa%d->count) ro_slice_err(__a%d, __b%d, __sa%d->count, \"array\"); ", id, id, id, id, id, id, id, id);
                    fprintf(g_em->out, "struct %s *__na%d = xmalloc(sizeof(struct %s)); __na%d->count = __b%d - __a%d; __na%d->cap = __na%d->count; __na%d->refcount = 1; ", san, id, san, id, id, id, id, id, id);
                    fprintf(g_em->out, "__na%d->elems = xmalloc(sizeof(%s) * (__na%d->count > 0 ? __na%d->count : 1)); ", id, ect, id, id);
                    fprintf(g_em->out, "for (int64_t __k%d = 0; __k%d < __na%d->count; __k%d++) __na%d->elems[__k%d] = __sa%d->elems[__a%d + __k%d]; __na%d; })", id, id, id, id, id, id, id, id, id, id);
                }
                free(elem);
                return;
            }
        }
        case EX_INDEX: {
            char *bt = em_infer_type(e->left);
            int id = em_tmp();
            if (strcmp(bt, "json") == 0) {
                char *it = em_infer_type(e->right);
                int is_str = strcmp(it, "string") == 0 || strcmp(it, "code") == 0;
                fprintf(g_em->out, "%s((RoJson *)(", is_str ? "ro_json_get_key" : "ro_json_get_index");
                em_expr(e->left, "json");
                fputs("), (", g_em->out);
                em_expr(e->right, is_str ? "string" : "i64");
                fputs("))", g_em->out);
                free(it);
                return;
            }
            if ((strcmp(bt, "string") == 0 || strcmp(bt, "code") == 0)) {
                fprintf(g_em->out, "({ char *__s%d = ", id);
                em_expr(e->left, "string");
                fprintf(g_em->out, "; int64_t __i%d = ", id);
                em_expr(e->right, "i64");
                if (em_is_owned_temp(e->left)) {
                    fprintf(g_em->out, "; int64_t __v%d = ro_str_index(__s%d, __i%d); ", id, id, id);
                    char tb[64];
                    snprintf(tb, sizeof tb, "__s%d", id);
                    em_emit_temp_release("string", tb);
                    fprintf(g_em->out, "__v%d; })", id);
                } else
                    fprintf(g_em->out, "; ro_str_index(__s%d, __i%d); })", id, id);
                return;
            }
            fprintf(g_em->out, "({ struct %s *__a%d = ", em_array_struct_name(bt), id);
            em_expr(e->left, bt);
            fprintf(g_em->out, "; int64_t __i%d = ", id);
            em_expr(e->right, "i64");
            fprintf(g_em->out, "; if (__i%d < 0 || __i%d >= __a%d->count) ro_index_err(__i%d, __a%d->count); ", id, id, id, id, id);
            if (em_is_owned_temp(e->left)) {
                char *et = ct_inner_type(bt);
                char tb[64];
                fprintf(g_em->out, "%s __v%d = __a%d->elems[__i%d]; ", em_ctype(et), id, id, id);
                if (em_is_owned_type(et)) {
                    snprintf(tb, sizeof tb, "__v%d", id);
                    char *rc = em_retain_call(et, tb);
                    if (rc) { fprintf(g_em->out, "%s; ", rc); free(rc); }
                }
                snprintf(tb, sizeof tb, "__a%d", id);
                em_emit_temp_release(bt, tb);
                fprintf(g_em->out, "__v%d; })", id);
                free(et);
            } else
                fprintf(g_em->out, "__a%d->elems[__i%d]; })", id, id);
            return;
        }
        case EX_FIELD: {
            char *bt = em_infer_type(e->left);
            if (strcmp(bt, "json") == 0) {
                if (strcmp(e->name, "len") == 0) {
                    fputs("ro_json_field_len((RoJson *)(", g_em->out);
                } else {
                    fprintf(g_em->out, "ro_json_get_field((RoJson *)(", g_em->out);
                }
                em_expr(e->left, "json");
                if (strcmp(e->name, "len") == 0) {
                    fputs("))", g_em->out);
                } else {
                    fprintf(g_em->out, "), \"%s\")", e->name);
                }
                return;
            }
            if (strcmp(bt, "map") == 0 && strcmp(e->name, "output") == 0) {
                fputs("ro_map_output((RoMap *)(", g_em->out);
                em_expr(e->left, "map");
                fputs("))", g_em->out);
                return;
            }
            if (strcmp(bt, "table") == 0) {
                const char *fn = strcmp(e->name, "rows") == 0 ? "ro_data_rows" :
                                 strcmp(e->name, "cols") == 0 ? "ro_data_cols" :
                                 strcmp(e->name, "slope") == 0 ? "ro_data_slope" :
                                 strcmp(e->name, "intercept") == 0 ? "ro_data_intercept" : "ro_data_score";
                fprintf(g_em->out, "%s((RoData *)(", fn);
                em_expr(e->left, "table");
                fputs("))", g_em->out);
                return;
            }
            if (strcmp(bt, "response") == 0) {
                const char *fn = strcmp(e->name, "status_code") == 0 ? "ro_resp_status" :
                                 strcmp(e->name, "ok") == 0 ? "ro_resp_ok" :
                                 strcmp(e->name, "text") == 0 ? "ro_resp_text" :
                                 strcmp(e->name, "url") == 0 ? "ro_resp_url" : "ro_resp_clen";
                fprintf(g_em->out, "%s((RoResponse *)(", fn);
                em_expr(e->left, "response");
                fputs("))", g_em->out);
                return;
            }
            if (strcmp(e->name, "len") == 0 &&
                ((strcmp(bt, "string") == 0 || strcmp(bt, "code") == 0) || em_is_array_type(bt))) {
                if (em_is_owned_temp(e->left)) {
                    int id = em_tmp();
                    char tb[64];
                    fprintf(g_em->out, "({ %s __recv%d = ", em_ctype(bt), id);
                    em_expr(e->left, bt);
                    if ((strcmp(bt, "string") == 0 || strcmp(bt, "code") == 0))
                        fprintf(g_em->out, "; int64_t __n%d = ro_str_cplen(__recv%d); ", id, id);
                    else
                        fprintf(g_em->out, "; int64_t __n%d = __recv%d->count; ", id, id);
                    snprintf(tb, sizeof tb, "__recv%d", id);
                    em_emit_temp_release(bt, tb);
                    fprintf(g_em->out, "__n%d; })", id);
                    return;
                }
                if ((strcmp(bt, "string") == 0 || strcmp(bt, "code") == 0)) {
                    fputs("ro_str_cplen(", g_em->out);
                    em_expr(e->left, "string");
                    fputc(')', g_em->out);
                } else {
                    fputc('(', g_em->out);
                    em_expr(e->left, bt);
                    fputs(")->count", g_em->out);
                }
                return;
            }
            if (em_is_result_type(bt)) {
                int id = em_tmp();
                const char *sname = em_result_struct_name(bt);
                fprintf(g_em->out, "({ struct %s __r%d = ", sname, id);
                em_expr(e->left, bt);
                fprintf(g_em->out, "; ");
                if (strcmp(e->name, "ok") == 0) fprintf(g_em->out, "__r%d.ok; })", id);
                else if (strcmp(e->name, "kind") == 0)
                    fprintf(g_em->out, "__r%d.ok ? ro_str_box_intern(\"\") : __r%d.kind; })", id, id);
                else if (strcmp(e->name, "message") == 0)
                    fprintf(g_em->out, "__r%d.ok ? ro_str_box_intern(\"\") : __r%d.message; })", id, id);
                else if (strcmp(e->name, "value") == 0)
                    fprintf(g_em->out, "(__r%d.ok ? __r%d.val : (ro_fatal_result(__r%d.kind, __r%d.message), __r%d.val)); })",
                            id, id, id, id, id);
                else fputs("0; })", g_em->out);
                return;
            }
            if (em_is_owned_temp(e->left)) {
                /* Fresh receiver: read the field (retaining it if
                 * owned), then release the receiver temporary. */
                int id = em_tmp();
                char *ft = em_infer_type(e);
                char tb[64];
                fprintf(g_em->out, "({ %s __recv%d = ", em_ctype(bt), id);
                em_expr(e->left, bt);
                fprintf(g_em->out, "; %s __v%d = __recv%d->f_%s; ",
                        em_ctype(ft), id, id, e->name);
                if (em_is_owned_type(ft)) {
                    snprintf(tb, sizeof tb, "__v%d", id);
                    char *rc = em_retain_call(ft, tb);
                    if (rc) { fprintf(g_em->out, "%s; ", rc); free(rc); }
                }
                snprintf(tb, sizeof tb, "__recv%d", id);
                em_emit_temp_release(bt, tb);
                fprintf(g_em->out, "__v%d; })", id);
                free(ft);
                return;
            }
            fputc('(', g_em->out);
            em_expr(e->left, bt);
            fprintf(g_em->out, ")->f_%s", e->name);
            return;
        }
        case EX_METHOD: {
            char *bt = em_infer_type(e->left);
            int id;
            if (strcmp(bt, "response") == 0) {
                if (strcmp(e->name, "json") == 0) {
                    fputs("ro_resp_json((RoResponse *)(", g_em->out);
                    em_expr(e->left, "response");
                    fputs("))", g_em->out);
                } else if (strcmp(e->name, "header") == 0 || strcmp(e->name, "has_header") == 0) {
                    fprintf(g_em->out, "ro_resp_%s((RoResponse *)(", e->name);
                    em_expr(e->left, "response");
                    fputs("), ", g_em->out);
                    em_expr(e->args[0], "string");
                    fputc(')', g_em->out);
                } else if (strcmp(e->name, "header_or") == 0) {
                    fputs("ro_resp_header_or((RoResponse *)(", g_em->out);
                    em_expr(e->left, "response");
                    fputs("), ", g_em->out);
                    em_expr(e->args[0], "string");
                    fputs(", ", g_em->out);
                    em_expr(e->args[1], "string");
                    fputc(')', g_em->out);
                }
                return;
            }
            if (e->left->kind == EX_VAR && strcmp(e->name, "new") == 0 &&
                find_class(e->left->name)) {
                ClassDef *cd = em_resolve_ctor_class(e->left->name, e);
                if (!cd) cd = find_class(e->left->name);
                FieldDef **allf = NULL;
                int nallf = class_all_fields(cd, &allf);
                em_emit_struct_for(cd->name);
                fprintf(g_em->out, "ro_ctor_%s(", em_type_suffix(cd->name));
                for (int i = 0; i < e->argc; i++) {
                    const char *ft = i < nallf ? allf[i]->decl_type : NULL;
                    if (i) fputs(", ", g_em->out);
                    /* alias argument: the new object's field takes its
                     * own reference (temp borrowed the holder's) */
                    if (ft && em_is_owned_type(ft) &&
                        ((e->args[i]->kind == EX_VAR || e->args[i]->kind == EX_FIELD ||
                         e->args[i]->kind == EX_INDEX) && !em_produces_owned(e->args[i]))) {
                        int tid = em_tmp();
                        fprintf(g_em->out, "({ %s __t%d = ", em_ctype(ft), tid);
                        em_expr(e->args[i], ft);
                        if (em_is_result_type(ft)) {
                            char *sn = em_result_struct_name(ft);
                            fprintf(g_em->out, "; ro_retain_%s(&__t%d); __t%d; })", sn, tid, tid);
                            free(sn);
                        } else {
                            char eb[64];
                            snprintf(eb, sizeof eb, "__t%d", tid);
                            char *rc = em_retain_call(ft, eb);
                            if (rc) fprintf(g_em->out, "; %s; __t%d; })", rc, tid);
                            else fprintf(g_em->out, "; __t%d; })", tid);
                            free(rc);
                        }
                    } else {
                        em_expr(e->args[i], ft);
                    }
                }
                fputc(')', g_em->out);
                free(allf);
                return;
            }
            if (strcmp(bt, "bool") == 0 && strcmp(e->name, "create_password") == 0) {
                fputs("ro_wireless_create_password((", g_em->out);
                em_expr(e->left, "bool");
                fputs("), (", g_em->out);
                if (e->argc > 0) em_expr(e->args[0], "string");
                else fputs("""", g_em->out);
                fputs("))", g_em->out);
                return;
            }
            if (em_is_result_type(bt) && strcmp(e->name, "unwrap") == 0) {
                id = em_tmp();
                fprintf(g_em->out, "({ struct %s __r%d = ", em_result_struct_name(bt), id);
                em_expr(e->left, bt);
                fprintf(g_em->out, "; if (!__r%d.ok) ro_fatal_result(__r%d.kind, __r%d.message); __r%d.val; })",
                        id, id, id, id);
                return;
            }
            if (strcmp(bt, "json") == 0 && strcmp(e->name, "len") == 0) {
                fputs("ro_json_len((RoJson *)(", g_em->out);
                em_expr(e->left, "json");
                fputs("))", g_em->out);
                return;
            }
            if (strcmp(e->name, "len") == 0 &&
                ((strcmp(bt, "string") == 0 || strcmp(bt, "code") == 0) || em_is_array_type(bt))) {
                if ((strcmp(bt, "string") == 0 || strcmp(bt, "code") == 0)) {
                    fputs("ro_str_cplen(", g_em->out);
                    em_expr(e->left, "string");
                    fputc(')', g_em->out);
                } else {
                    fputc('(', g_em->out);
                    em_expr(e->left, bt);
                    fputs(")->count", g_em->out);
                }
                return;
            }
            if (em_is_array_type(bt)) {
                char *elem = ct_inner_type(bt);
                id = em_tmp();
                if (strcmp(e->name, "push") == 0) {
                    fprintf(g_em->out, "({ struct %s *__a%d = ", em_array_struct_name(bt), id);
                    em_expr(e->left, bt);
                    fprintf(g_em->out, "; %s __v%d = ", em_ctype(elem), id);
                    if (e->argc > 0) em_expr(e->args[0], elem);
                    else fputs("0", g_em->out);
                    if (e->argc > 0 && em_is_owned_type(elem) &&
                        ((e->args[0]->kind == EX_VAR || e->args[0]->kind == EX_FIELD ||
                         e->args[0]->kind == EX_INDEX) && !em_produces_owned(e->args[0]))) {
                        if (em_is_result_type(elem)) {
                            char *sn = em_result_struct_name(elem);
                            fprintf(g_em->out, "; ro_retain_%s(&__v%d)", sn, id);
                            free(sn);
                        } else {
                            char eb[64];
                            snprintf(eb, sizeof eb, "__v%d", id);
                            char *rc = em_retain_call(elem, eb);
                            if (rc) { fprintf(g_em->out, "; %s", rc); free(rc); }
                        }
                    }
                    fprintf(g_em->out, "; if (__a%d->count >= __a%d->cap) { __a%d->cap = __a%d->cap ? __a%d->cap * 2 : 8; __a%d->elems = xrealloc(__a%d->elems, (size_t)__a%d->cap * sizeof(%s)); } __a%d->elems[__a%d->count++] = __v%d; })",
                            id, id, id, id, id, id, id, id, em_ctype(elem), id, id, id);
                    return;
                }
                if (strcmp(e->name, "join") == 0) {
                    fprintf(g_em->out, "({ struct %s *__a%d = ", em_array_struct_name(bt), id);
                    em_expr(e->left, bt);
                    fprintf(g_em->out, "; char *__sep%d = ", id);
                    if (e->argc > 0) em_expr(e->args[0], "string");
                    else fputs("\"\"", g_em->out);
                    fprintf(g_em->out, "; StrBuf __jb%d = {0}; for (int64_t __ji%d = 0; __ji%d < __a%d->count; __ji%d++) { if (__ji%d) sb_puts(&__jb%d, __sep%d); sb_puts(&__jb%d, __a%d->elems[__ji%d]); } ro_str_box_take(__jb%d.buf ? __jb%d.buf : xstrdup2(\"\")); })",
                            id, id, id, id, id, id, id, id, id, id, id, id, id, id);
                    return;
                }
                if (strcmp(e->name, "sort") == 0) {
                    const char *helper = NULL;
                    if (strcmp(elem, "i8") == 0 || strcmp(elem, "i16") == 0 ||
                        strcmp(elem, "i32") == 0 || strcmp(elem, "i64") == 0 ||
                        strcmp(elem, "char") == 0) helper = strcmp(elem, "char") == 0 ? "ro_sort_i64" : NULL;
                    {
                        static const char *const snames[] = { "i8", "i16", "i32", "i64", "u8", "u16", "u32", "u64", "f32", "f64", "bool" };
                        static const char *const shelp[] = { "ro_sort_i8", "ro_sort_i16", "ro_sort_i32", "ro_sort_i64", "ro_sort_u8", "ro_sort_u16", "ro_sort_u32", "ro_sort_u64", "ro_sort_f32", "ro_sort_f64", "ro_sort_bool" };
                        if (!helper) {
                            for (size_t si = 0; si < sizeof(snames) / sizeof(snames[0]); si++)
                                if (strcmp(elem, snames[si]) == 0) helper = shelp[si];
                        }
                    }
                    if (!helper && (strcmp(elem, "string") == 0 || strcmp(elem, "code") == 0)) helper = "ro_sort_str";
                    if (!helper) helper = "ro_sort_i64";
                    fprintf(g_em->out, "({ struct %s *__a%d = ", em_array_struct_name(bt), id);
                    em_expr(e->left, bt);
                    fprintf(g_em->out, "; %s(__a%d->elems, __a%d->count); 0; })", helper, id, id);
                    return;
                }
                if (strcmp(e->name, "reverse") == 0) {
                    fprintf(g_em->out, "({ struct %s *__a%d = ", em_array_struct_name(bt), id);
                    em_expr(e->left, bt);
                    fprintf(g_em->out, "; ro_arr_reverse((void *)__a%d->elems, __a%d->count, sizeof(%s)); 0; })",
                            id, id, em_ctype(elem));
                    return;
                }
                if (strcmp(e->name, "contains") == 0) {
                    fprintf(g_em->out, "({ struct %s *__a%d = ", em_array_struct_name(bt), id);
                    em_expr(e->left, bt);
                    fprintf(g_em->out, "; %s __v%d = ", em_ctype(elem), id);
                    if (e->argc > 0) em_expr(e->args[0], elem);
                    else fputs("0", g_em->out);
                    if (strcmp(elem, "string") == 0 || strcmp(elem, "code") == 0) {
                        fprintf(g_em->out, "; ro_arr_contains_str(__a%d->elems, __a%d->count, __v%d); })", id, id, id);
                    } else if (strcmp(elem, "f64") == 0 || strcmp(elem, "f32") == 0) {
                        fprintf(g_em->out, "; ({ _Bool __r%d = 0; for (int64_t __ci%d = 0; __ci%d < __a%d->count; __ci%d++) if (__a%d->elems[__ci%d] == __v%d) { __r%d = 1; break; } __r%d; }); })",
                                id, id, id, id, id, id, id, id, id, id);
                    } else {
                        fprintf(g_em->out, "; ro_arr_contains((const void *)__a%d->elems, __a%d->count, sizeof(%s), &__v%d); })",
                                id, id, em_ctype(elem), id);
                    }
                    return;
                }
                if (strcmp(e->name, "pop") == 0) {
                    fprintf(g_em->out, "({ struct %s *__a%d = ", em_array_struct_name(bt), id);
                    em_expr(e->left, bt);
                    fprintf(g_em->out, "; if (__a%d->count <= 0) ro_fatal_range(\"pop from empty array\"); __a%d->elems[--__a%d->count]; })",
                            id, id, id);
                    return;
                }
            }
            if ((strcmp(bt, "string") == 0 || strcmp(bt, "code") == 0)) {
                /* String methods (B11). .len() handled above. Receiver
                 * (and args) are bound into uniquely-named temps. */
                const char *mname = e->name;
                int base = em_tmp();
                char sbuf[64], abuf[64], bbuf[64];
                snprintf(sbuf, sizeof sbuf, "__sb%d", base);
                snprintf(abuf, sizeof abuf, "__sa%d", base);
                snprintf(bbuf, sizeof bbuf, "__sb2_%d", base);
                if (strcmp(mname, "repeat") == 0) {
                    fprintf(g_em->out, "({ char *%s = ", sbuf);
                    em_expr(e->left, "string");
                    fprintf(g_em->out, "; int64_t %s = ", abuf);
                    if (e->argc > 0) em_expr(e->args[0], "i64");
                    else fputs("0", g_em->out);
                    fprintf(g_em->out, "; ro_str_repeat(%s, %s); })", sbuf, abuf);
                    return;
                }
                if (strcmp(mname, "byte_len") == 0) {
                    fprintf(g_em->out, "({ char *%s = ", sbuf);
                    em_expr(e->left, "string");
                    fprintf(g_em->out, "; ((RoStrHdr *)((char *)%s - sizeof(RoStrHdr)))->len; })", sbuf);
                    return;
                }
                if (strcmp(mname, "byte_at") == 0) {
                    fprintf(g_em->out, "({ char *%s = ", sbuf);
                    em_expr(e->left, "string");
                    fprintf(g_em->out, "; int64_t %s = ", abuf);
                    if (e->argc > 0) em_expr(e->args[0], "i64");
                    else fputs("0", g_em->out);
                    fprintf(g_em->out, "; ({ int64_t __bl = ((RoStrHdr *)((char *)%s - sizeof(RoStrHdr)))->len; if (%s < 0 || %s >= __bl) { fprintf(stderr, \"error[range]: byte index %%lld out of bounds for string of length %%lld bytes\\n\", (long long)%s, (long long)__bl); exit(5); } (int64_t)(unsigned char)%s[%s]; }); })", sbuf, abuf, abuf, abuf, sbuf, abuf);
                    return;
                }
                if (strcmp(mname, "find_byte") == 0) {
                    if (e->argc > 0 && e->args[0]->kind == EX_STRING) {
                        const char *lit = e->args[0]->str_val ? e->args[0]->str_val : "";
                        size_t llen = strlen(lit);
                        fprintf(g_em->out, "({ char *%s = ", sbuf);
                        em_expr(e->left, "string");
                        fprintf(g_em->out, "; int64_t %s = ", bbuf);
                        if (e->argc > 1) em_expr(e->args[1], "i64");
                        else fputs("0", g_em->out);
                        if (llen == 1) {
                            fprintf(g_em->out, "; ({ int64_t __bl = ((RoStrHdr *)((char *)%s - sizeof(RoStrHdr)))->len; if (%s < 0 || %s > __bl) { fprintf(stderr, \"error[range]: byte index %%lld out of bounds for string of length %%lld bytes\\n\", (long long)%s, (long long)__bl); exit(5); } const char *__p = %s + %s; const char *__e = %s + __bl; const char *__lim = __p + 240 < __e ? __p + 240 : __e; uint64_t __bc = (uint64_t)%u * 0x0101010101010101ULL; while (__p + 8 <= __lim) { uint64_t __w; memcpy(&__w, __p, 8); uint64_t __x = __w ^ __bc; if ((__x - 0x0101010101010101ULL) & ~__x & 0x8080808080808080ULL) break; __p += 8; } while (__p < __lim && (unsigned char)*__p != %u) __p++; const char *__hit = NULL; if (__p < __lim) __hit = __p; else if (__p < __e) __hit = memchr(__p, %u, (size_t)(__e - __p)); __hit ? (int64_t)(__hit - %s) : -1; }); })", sbuf, bbuf, bbuf, bbuf, sbuf, bbuf, sbuf, (unsigned)(unsigned char)lit[0], (unsigned)(unsigned char)lit[0], (unsigned)(unsigned char)lit[0], sbuf);
                        } else {
                            fprintf(g_em->out, "; ({ int64_t __bl = ((RoStrHdr *)((char *)%s - sizeof(RoStrHdr)))->len; if (%s < 0 || %s > __bl) { fprintf(stderr, \"error[range]: byte index %%lld out of bounds for string of length %%lld bytes\\n\", (long long)%s, (long long)__bl); exit(5); } const char *__hit = strstr(%s + %s, ", sbuf, bbuf, bbuf, bbuf, sbuf, bbuf);
                            em_c_string(lit);
                            fprintf(g_em->out, "); __hit ? (int64_t)(__hit - %s) : -1; }); })", sbuf);
                        }
                        return;
                    }
                    fprintf(g_em->out, "({ char *%s = ", sbuf);
                    em_expr(e->left, "string");
                    fprintf(g_em->out, "; char *%s = ", abuf);
                    if (e->argc > 0) em_expr(e->args[0], "string");
                    else fputs("\"\"", g_em->out);
                    fprintf(g_em->out, "; int64_t %s = ", bbuf);
                    if (e->argc > 1) em_expr(e->args[1], "i64");
                    else fputs("0", g_em->out);
                    fprintf(g_em->out, "; ro_find_byte(%s, %s, %s); })", sbuf, abuf, bbuf);
                    return;
                }
                if (strcmp(mname, "byte_slice") == 0) {
                    fprintf(g_em->out, "({ char *%s = ", sbuf);
                    em_expr(e->left, "string");
                    fprintf(g_em->out, "; int64_t %s = ", abuf);
                    if (e->argc > 0) em_expr(e->args[0], "i64");
                    else fputs("0", g_em->out);
                    fprintf(g_em->out, "; int64_t %s = ", bbuf);
                    if (e->argc > 1) em_expr(e->args[1], "i64");
                    else fputs("0", g_em->out);
                    fprintf(g_em->out, "; ro_byte_slice(%s, %s, %s); })", sbuf, abuf, bbuf);
                    return;
                }
                if (strcmp(mname, "trim") == 0 || strcmp(mname, "trim_start") == 0 ||
                    strcmp(mname, "trim_end") == 0) {
                    int mode = strcmp(mname, "trim_start") == 0 ? 1
                             : strcmp(mname, "trim_end") == 0 ? 2 : 0;
                    fprintf(g_em->out, "({ char *%s = ", sbuf);
                    em_expr(e->left, "string");
                    fprintf(g_em->out, "; ro_str_trim(%s, %d); })", sbuf, mode);
                    return;
                }
                if (strcmp(mname, "to_upper") == 0 || strcmp(mname, "to_lower") == 0) {
                    fprintf(g_em->out, "({ char *%s = ", sbuf);
                    em_expr(e->left, "string");
                    fprintf(g_em->out, "; ro_str_case(%s, %d); })",
                            sbuf, strcmp(mname, "to_upper") == 0 ? 1 : 0);
                    return;
                }
                if (strcmp(mname, "contains") == 0 ||
                    strcmp(mname, "starts_with") == 0 ||
                    strcmp(mname, "ends_with") == 0) {
                    fprintf(g_em->out, "({ char *%s = ", sbuf);
                    em_expr(e->left, "string");
                    fprintf(g_em->out, "; char *%s = ", abuf);
                    if (e->argc > 0) em_expr(e->args[0], "string");
                    else fputs("\"\"", g_em->out);
                    if (strcmp(mname, "contains") == 0)
                        fprintf(g_em->out, "; ro_str_contains(%s, %s); })", sbuf, abuf);
                    else if (strcmp(mname, "starts_with") == 0)
                        fprintf(g_em->out, "; ro_str_contains_at(%s, %s, 0); })", sbuf, abuf);
                    else
                        fprintf(g_em->out, "; ro_str_contains_at(%s, %s, ro_str_cplen(%s) - ro_str_cplen(%s)); })",
                                sbuf, abuf, sbuf, abuf);
                    return;
                }
                if (strcmp(mname, "replace") == 0) {
                    fprintf(g_em->out, "({ char *%s = ", sbuf);
                    em_expr(e->left, "string");
                    fprintf(g_em->out, "; char *%s = ", abuf);
                    if (e->argc > 0) em_expr(e->args[0], "string"); else fputs("\"\"", g_em->out);
                    fprintf(g_em->out, "; char *%s = ", bbuf);
                    if (e->argc > 1) em_expr(e->args[1], "string"); else fputs("\"\"", g_em->out);
                    fprintf(g_em->out, "; ro_str_replace(%s, %s, %s); })", sbuf, abuf, bbuf);
                    return;
                }
                if (strcmp(mname, "split") == 0) {
                    /* split builds a [string]; delegate to a helper
                     * emitted in the prelude (ro_str_split). */
                    fprintf(g_em->out, "({ char *%s = ", sbuf);
                    em_expr(e->left, "string");
                    fprintf(g_em->out, "; int64_t __sep%d = ", base);
                    if (e->argc > 0) em_expr(e->args[0], "char");
                    else fputs("' '", g_em->out);
                    fprintf(g_em->out, "; ro_str_split(%s, __sep%d); })", sbuf, base);
                    return;
                }
                fputs("0", g_em->out);
                return;
            }
            {
                /* Virtual dispatch (B8): call through the dispatcher
                 * for the receiver's *declared* type; it selects the
                 * most-derived implementation by runtime klass tag.
                 * `super.m()` uses the super-dispatcher, which starts
                 * at the parent's own implementation. */
                const char *decl_type = bt;
                int is_super = 0;
                if (e->left->kind == EX_VAR && strcmp(e->left->name, "super") == 0) {
                    const char *self_t = em_var_type("self");
                    ClassDef *defcd = self_t ? find_class(self_t) : NULL;
                    if (defcd && defcd->parent_name) {
                        decl_type = defcd->parent_name;
                        is_super = 1;
                    }
                }
                char mangled[512];
                snprintf(mangled, sizeof mangled, "%s.%s", decl_type, e->name);
                FuncDef *fn = find_method_virtual(decl_type, NULL, e->name);
                if (!fn) {
                    /* Closure-typed field call (B9): recv.step(args). */
                    ClassDef *fcd = find_class(bt);
                    if (fcd) {
                        FieldDef **allf = NULL;
                        int nallf = class_all_fields(fcd, &allf);
                        for (int fi = 0; fi < nallf; fi++) {
                            if (strcmp(allf[fi]->name, e->name) == 0 &&
                                em_is_fn_type(allf[fi]->decl_type)) {
                                char *ft = xstrdup(allf[fi]->decl_type);
                                free(allf);
                                Expr fe;
                                memset(&fe, 0, sizeof fe);
                                fe.kind = EX_FIELD;
                                fe.left = e->left;
                                fe.name = e->name;
                                fe.line = e->line; fe.col = e->col;
                                em_emit_invoke_through(ft, e, &fe, NULL);
                                free(ft);
                                return;
                            }
                        }
                        free(allf);
                    }
                }
                if (fn && fn->type_param_count > 0) {
                    /* Generic method (B10+): resolve instantiation and
                     * call through its per-instantiation dispatcher. */
                    char **gargs = NULL;
                    int ngargs = 0;
                    int gargs_owned = 0;
                    if (e->type_arg_count > 0) {
                        gargs = e->type_args;
                        ngargs = e->type_arg_count;
                    } else {
                        char **actuals = xmalloc(sizeof(char *) * (size_t)(e->argc > 0 ? e->argc : 1));
                        for (int i = 0; i < e->argc; i++) actuals[i] = em_infer_type(e->args[i]);
                        int save_np = fn->type_param_count;
                        gargs = em_infer_generic(fn->param_types, fn->param_count,
                                                 actuals, e->argc,
                                                 fn->type_params, save_np, fn->name);
                        ngargs = save_np;
                        gargs_owned = gargs != NULL;
                        for (int i = 0; i < e->argc; i++) free(actuals[i]);
                        free(actuals);
                    }
                    if (gargs) {
                        em_emit_generic_method_call(e, bt, decl_type, is_super, fn, gargs, ngargs);
                        if (gargs_owned) {
                            for (int i = 0; i < ngargs; i++) free(gargs[i]);
                            free(gargs);
                        }
                        return;
                    }
                }
                int base = em_tmp();
                const char *mrets = (fn && fn->ret_type) ? fn->ret_type : "void";
                int misvoid = strcmp(mrets, "void") == 0;
                int rel_recv = em_is_owned_type(bt) && em_produces_owned(e->left);
                char **meff = xmalloc(sizeof(char *) * (size_t)(e->argc > 0 ? e->argc : 1));
                int *mrelf = xmalloc(sizeof(int) * (size_t)(e->argc > 0 ? e->argc : 1));
                int mnrel = rel_recv ? 1 : 0;
                for (int i = 0; i < e->argc; i++) {
                    const char *pt = (fn && i < fn->param_count) ? fn->param_types[i] : NULL;
                    char *at = em_infer_type(e->args[i]);
                    meff[i] = xstrdup(pt ? pt : at);
                    mrelf[i] = em_arg_temp_released(pt, e->args[i]);
                    if (mrelf[i]) mnrel++;
                    free(at);
                }
                fputs("({ ", g_em->out);
                fprintf(g_em->out, "%s __recv%d = ", em_ctype(bt), base);
                em_expr(e->left, bt);
                for (int i = 0; i < e->argc; i++) {
                    const char *pt = (fn && i < fn->param_count) ? fn->param_types[i] : NULL;
                    em_emit_struct_for(meff[i]);
                    fprintf(g_em->out, "; %s __a%d_%d = ", em_ctype(meff[i]), base, i);
                    em_expr(e->args[i], pt);
                }
                fputs("; ", g_em->out);
                em_depth_sync();
                if (mnrel && !misvoid) fprintf(g_em->out, "%s __res%d = ", em_ctype(mrets), base);
                if (is_super)
                    fprintf(g_em->out, "ro_disp_super_%s_%s((void *)__recv%d", em_type_suffix(decl_type), em_type_suffix(e->name), base);
                else
                    fprintf(g_em->out, "ro_disp_%s_%s((void *)__recv%d", em_type_suffix(decl_type), em_type_suffix(e->name), base);
                for (int i = 0; i < e->argc; i++)
                    fprintf(g_em->out, ", __a%d_%d", base, i);
                fputs("); ", g_em->out);
                if (mnrel) {
                    char tb[64];
                    if (rel_recv) {
                        snprintf(tb, sizeof tb, "__recv%d", base);
                        em_emit_temp_release(bt, tb);
                    }
                    for (int i = 0; i < e->argc; i++) {
                        if (!mrelf[i]) continue;
                        snprintf(tb, sizeof tb, "__a%d_%d", base, i);
                        em_emit_temp_release(meff[i], tb);
                    }
                    if (!misvoid) fprintf(g_em->out, "__res%d; })", base);
                    else fputs("(void)0; })", g_em->out);
                } else {
                    fputs("})", g_em->out);
                }
                for (int i = 0; i < e->argc; i++) free(meff[i]);
                free(meff);
                free(mrelf);
                return;
            }
        }
        case EX_CLOSURE: {
            FuncDef *lf = find_function(e->name);
            if (!lf) { fputs("0", g_em->out); return; }
            int is_generic = lf->type_param_count > 0;
            char *ft = em_fn_type_of_func(lf);
            if (is_generic) em_emit_gencl_struct(lf->name);
            else em_emit_struct_for(ft);
            em_record_lambda(lf, 0);
            /* re-fetch: recording may have reallocated the registry */
            EmLambdaInfo *info = em_lambda_find(lf->name);
            char *cs;
            if (is_generic) {
                cs = xmalloc(strlen(lf->name) + 8);
                sprintf(cs, "GenCl_%s", lf->name);
            } else cs = em_closure_struct_name(ft);
            int id = em_tmp();
            fprintf(g_em->out,
                "({ struct %s *__cl%d = xmalloc(sizeof(struct %s)); __cl%d->refcount = 1; "
                "struct Env_%s *__env%d = xmalloc(sizeof(struct Env_%s)); ",
                cs, id, cs, id, lf->name, id, lf->name);
            for (int i = 0; i < info->cap_count; i++) {
                const char *ct = info->cap_types[i];
                int is_ref = em_is_array_type(ct) || em_is_fn_type(ct) || find_class(ct) ||
                             find_enum_fwd(ct);
                if (info->cap_is_cell[i]) {
                    /* Mutable capture: heap cell holding the value. */
                    char *cct;
                    if (info->cap_gen_origins && info->cap_gen_origins[i]) {
                        cct = xmalloc(strlen(info->cap_gen_origins[i]) + 24);
                        sprintf(cct, "struct GenCl_%s *", info->cap_gen_origins[i]);
                    } else cct = em_ctype(ct);
                    fprintf(g_em->out, "%s *__cell%d_%d = xmalloc(sizeof(%s)); *__cell%d_%d = v_%s; ",
                            cct, id, i, cct, id, i, info->cap_names[i]);
                    free(cct);
                    if (is_ref || strcmp(ct, "string") == 0) {
                        char eb[600];
                        snprintf(eb, sizeof eb, "v_%s", info->cap_names[i]);
                        char *rc = em_retain_call(ct, eb);
                        if (rc) { fprintf(g_em->out, "%s; ", rc); free(rc); }
                    }
                    fprintf(g_em->out, "__env%d->f_%s = __cell%d_%d; ",
                            id, info->cap_names[i], id, i);
                    if (em_is_result_type(ct)) {
                        char *sn = em_result_struct_name(ct);
                        fprintf(g_em->out, "ro_retain_%s(__env%d->f_%s); ",
                                sn, id, info->cap_names[i]);
                        free(sn);
                    }
                } else if (g_em->let_name && !g_em->let_self_patch &&
                           strcmp(info->cap_names[i], g_em->let_name) == 0) {
                    /* The capture IS the variable this let's initializer
                     * is producing: its C slot still holds the previous
                     * iteration's (freed) value or garbage. The lambda
                     * body never references it (not self_patch), so
                     * capture NULL instead of reading the stale slot —
                     * reading it was a use-after-free in loops. */
                    fprintf(g_em->out, "__env%d->f_%s = NULL; ",
                            id, info->cap_names[i]);
                } else {
                    fprintf(g_em->out, "__env%d->f_%s = v_%s; ",
                            id, info->cap_names[i], info->cap_names[i]);
                    if (is_ref || strcmp(ct, "string") == 0) {
                        char eb[600];
                        snprintf(eb, sizeof eb, "v_%s", info->cap_names[i]);
                        char *rc = em_retain_call(ct, eb);
                        if (rc) { fprintf(g_em->out, "%s; ", rc); free(rc); }
                    }
                    else if (em_is_result_type(ct)) {
                        char *sn = em_result_struct_name(ct);
                        fprintf(g_em->out, "ro_retain_%s(&__env%d->f_%s); ",
                                sn, id, info->cap_names[i]);
                        free(sn);
                    }
                }
            }
            if (is_generic) {
                fprintf(g_em->out,
                    "__cl%d->env = __env%d; "
                    "__cl%d->release_env = ro_envrel_%s; __cl%d; })",
                    id, id, id, lf->name, id);
            } else {
                fprintf(g_em->out,
                    "__cl%d->env = __env%d; __cl%d->call = ro_fn_%s; "
                    "__cl%d->release_env = ro_envrel_%s; __cl%d; })",
                    id, id, id, lf->name, id, lf->name, id);
            }
            free(cs);
            free(ft);
            return;
        }
        case EX_INVOKE: {
            char *ft = em_infer_type(e->left);
            if (e->left->kind == EX_VAR && em_var_gen_origin(e->left->name))
                em_emit_invoke_through(ft, e, NULL, e->left->name);
            else
                em_emit_invoke_through(ft, e, e->left, NULL);
            free(ft);
            return;
        }
        case EX_ENUMVAL: {
            EnumDef *ed = find_enum_fwd(e->name);
            int vi = -1;
            int pc = 0;
            if (ed) {
                for (int i = 0; i < ed->variant_count; i++)
                    if (strcmp(ed->variants[i].name, e->err_kind) == 0) {
                        vi = i; pc = ed->variants[i].payload_count; break;
                    }
            }
            if (ed && ed->type_param_count > 0 && vi >= 0) {
                int save_np = ed->type_param_count;
                char **actuals = xmalloc(sizeof(char *) * (size_t)(e->argc > 0 ? e->argc : 1));
                for (int i = 0; i < e->argc; i++) actuals[i] = em_infer_type(e->args[i]);
                char **gargs = em_infer_generic(ed->variants[vi].payload_types,
                                                ed->variants[vi].payload_count,
                                                actuals, e->argc,
                                                ed->type_params, save_np, ed->name);
                for (int i = 0; i < e->argc; i++) free(actuals[i]);
                free(actuals);
                if (gargs) {
                    EnumDef *clone = instantiate_enum_with_args(ed, gargs, save_np, NULL);
                    for (int i = 0; i < save_np; i++) free(gargs[i]);
                    free(gargs);
                    if (clone) ed = clone;
                }
            }
            if (ed) em_emit_struct_for(ed->name);
            int id = em_tmp();
            fprintf(g_em->out, "({ struct %s *__e%d = xmalloc(sizeof(struct %s)); __e%d->variant = %d; __e%d->refcount = 1; ",
                    em_enum_cname(ed ? ed->name : e->name), id,
                    em_enum_cname(ed ? ed->name : e->name), id, vi, id);
            for (int i = 0; i < e->argc && i < pc; i++) {
                const char *pt = ed->variants[vi].payload_types[i];
                fprintf(g_em->out, "__e%d->u.v%d.p%d = ", id, vi, i);
                em_expr(e->args[i], pt);
                /* alias payload: the enum box takes its own reference */
                if (em_is_owned_type(pt) &&
                    ((e->args[i]->kind == EX_VAR || e->args[i]->kind == EX_FIELD ||
                     e->args[i]->kind == EX_INDEX) && !em_produces_owned(e->args[i]))) {
                    if (em_is_result_type(pt)) {
                        char *sn = em_result_struct_name(pt);
                        fprintf(g_em->out, "; ro_retain_%s(&__e%d->u.v%d.p%d)", sn, id, vi, i);
                        free(sn);
                    } else {
                        char eb[80];
                        snprintf(eb, sizeof eb, "__e%d->u.v%d.p%d", id, vi, i);
                        char *rc = em_retain_call(pt, eb);
                        if (rc) { fprintf(g_em->out, "; %s", rc); free(rc); }
                    }
                }
                fputs("; ", g_em->out);
            }
            fprintf(g_em->out, "__e%d; })", id);
            return;
        }
        case EX_CALL: {
            if (strcmp(e->name, "chr") == 0) {
                fputs("ro_chr_str(", g_em->out);
                if (e->argc > 0) em_expr(e->args[0], "i64");
                else fputs("0", g_em->out);
                fputc(')', g_em->out);
                return;
            }
            if (strcmp(e->name, "ord") == 0) {
                fputs("((int64_t)(", g_em->out);
                if (e->argc > 0) em_expr(e->args[0], "char");
                else fputs("0", g_em->out);
                fputs("))", g_em->out);
                return;
            }
            if (is_math_builtin(e->name) && !find_function(e->name)) {
                if (strcmp(e->name, "sqrt") == 0 || strcmp(e->name, "floor") == 0 ||
                    strcmp(e->name, "ceil") == 0) {
                    fprintf(g_em->out, "%s((double)(", e->name);
                    if (e->argc > 0) em_expr(e->args[0], "f64");
                    else fputs("0", g_em->out);
                    fputs("))", g_em->out);
                    return;
                }
                if (strcmp(e->name, "pow") == 0) {
                    fputs("pow((double)(", g_em->out);
                    if (e->argc > 0) em_expr(e->args[0], "f64");
                    else fputs("0", g_em->out);
                    fputs("), (double)(", g_em->out);
                    if (e->argc > 1) em_expr(e->args[1], "f64");
                    else fputs("0", g_em->out);
                    fputs("))", g_em->out);
                    return;
                }
                if (strcmp(e->name, "abs") == 0) {
                    char *at = e->argc > 0 ? em_infer_type(e->args[0]) : xstrdup("i64");
                    int isf = strcmp(at, "f64") == 0 || strcmp(at, "f32") == 0;
                    int isu = strcmp(at, "u64") == 0;
                    free(at);
                    if (isf) {
                        fputs("fabs((double)(", g_em->out);
                        if (e->argc > 0) em_expr(e->args[0], "f64");
                        fputs("))", g_em->out);
                    } else if (isu) {
                        if (e->argc > 0) em_expr(e->args[0], "u64");
                        else fputs("0", g_em->out);
                    } else {
                        fputs("ro_abs_i64(", g_em->out);
                        if (e->argc > 0) em_expr(e->args[0], "i64");
                        else fputs("0", g_em->out);
                        fputc(')', g_em->out);
                    }
                    return;
                }
                /* min/max */
                {
                    char *t0 = e->argc > 0 ? em_infer_type(e->args[0]) : xstrdup("i64");
                    char *t1 = e->argc > 1 ? em_infer_type(e->args[1]) : xstrdup("i64");
                    int isf = ct_is_float_type(t0) || ct_is_float_type(t1);
                    const char *pr = ct_promote(t0, t1);
                    int isu = pr[0] == 'u';
                    free(t0); free(t1);
                    int ism = strcmp(e->name, "min") == 0;
                    if (isf) {
                        fputs(ism ? "ro_min_f64((double)(" : "ro_max_f64((double)(", g_em->out);
                        if (e->argc > 0) em_expr(e->args[0], "f64");
                        fputs("), (double)(", g_em->out);
                        if (e->argc > 1) em_expr(e->args[1], "f64");
                        fputs("))", g_em->out);
                    } else if (isu) {
                        fputs(ism ? "ro_min_u64((uint64_t)(" : "ro_max_u64((uint64_t)(", g_em->out);
                        if (e->argc > 0) em_expr(e->args[0], "u64");
                        fputs("), (uint64_t)(", g_em->out);
                        if (e->argc > 1) em_expr(e->args[1], "u64");
                        fputs("))", g_em->out);
                    } else {
                        fputs(ism ? "ro_min_i64((int64_t)(" : "ro_max_i64((int64_t)(", g_em->out);
                        if (e->argc > 0) em_expr(e->args[0], "i64");
                        fputs("), (int64_t)(", g_em->out);
                        if (e->argc > 1) em_expr(e->args[1], "i64");
                        fputs("))", g_em->out);
                    }
                    return;
                }
            }
            if (strcmp(e->name, "ok") == 0) {
                char *payload_type;
                char *want_type = NULL;
                int is_void_payload = 0;
                if (expected && em_is_result_type(expected)) {
                    char *vt = NULL, *ek = NULL;
                    result_type_parts(expected, &vt, &ek);
                    want_type = xstrdup(expected);
                    payload_type = vt ? vt : xstrdup("unknown");
                } else {
                    want_type = em_infer_type(e);
                    payload_type = e->argc ? em_infer_type(e->args[0]) : xstrdup("unknown");
                }
                is_void_payload = strcmp(payload_type, "void") == 0;
                em_emit_struct_for(want_type);
                if (is_void_payload) {
                    fputs("({ ", g_em->out);
                    if (e->argc > 0) {
                        fputs("(void)(", g_em->out);
                        em_expr(e->args[0], NULL);
                        fputs("); ", g_em->out);
                    }
                    fprintf(g_em->out, "((struct %s){ .ok = 1, .kind = \"unknown\", .message = NULL, .val = 0 }); })",
                            em_result_struct_name(want_type));
                } else {
                    fprintf(g_em->out, "((struct %s){ .ok = 1, .kind = \"unknown\", .message = NULL, .val = ",
                            em_result_struct_name(want_type));
                    if (e->argc > 0 && em_is_owned_type(payload_type) &&
                        ((e->args[0]->kind == EX_VAR || e->args[0]->kind == EX_FIELD ||
                         e->args[0]->kind == EX_INDEX) && !em_produces_owned(e->args[0]))) {
                        /* alias payload: the Result takes its own ref */
                        int tid = em_tmp();
                        fprintf(g_em->out, "({ %s __t%d = ", em_ctype(payload_type), tid);
                        em_expr(e->args[0], payload_type);
                        if (em_is_result_type(payload_type)) {
                            char *sn = em_result_struct_name(payload_type);
                            fprintf(g_em->out, "; ro_retain_%s(&__t%d); __t%d; })", sn, tid, tid);
                            free(sn);
                        } else {
                            char eb[64];
                            snprintf(eb, sizeof eb, "__t%d", tid);
                            char *rc = em_retain_call(payload_type, eb);
                            if (rc) fprintf(g_em->out, "; %s; __t%d; })", rc, tid);
                            else fprintf(g_em->out, "; __t%d; })", tid);
                            free(rc);
                        }
                    } else if (e->argc > 0) em_expr(e->args[0], payload_type);
                    else fputs("0", g_em->out);
                    fputs(" })", g_em->out);
                }
                return;
            }
            if (strncmp(e->name, "err_", 4) == 0) {
                char *want_type;
                if (expected && em_is_result_type(expected)) want_type = xstrdup(expected);
                else want_type = em_infer_type(e);
                em_emit_struct_for(want_type);
                fprintf(g_em->out, "((struct %s){ .ok = 0, .kind = \"%s\", .message = ",
                        em_result_struct_name(want_type), e->name + 4);
                if (e->argc > 0 && em_is_alias_expr(e->args[0])) {
                    /* borrowed message: the Result takes its own ref */
                    int tid = em_tmp();
                    char tb[64];
                    snprintf(tb, sizeof tb, "__t%d", tid);
                    fprintf(g_em->out, "({ char *%s = ", tb);
                    em_expr(e->args[0], "string");
                    fprintf(g_em->out, "; ro_str_retain(%s); %s; })", tb, tb);
                } else if (e->argc > 0) em_expr(e->args[0], "string");
                else fputs("ro_str_box_intern(\"error\")", g_em->out);
                fputs(" })", g_em->out);
                return;
            }
            if (strcmp(e->name, "name_and_start_wifi") == 0 || strcmp(e->name, "name_and_start_blues") == 0) {
                fputs(strcmp(e->name, "name_and_start_wifi") == 0 ? "ro_name_and_start_wifi(" : "ro_name_and_start_blues(", g_em->out);
                if (e->argc > 0) em_expr(e->args[0], "string");
                fputc(')', g_em->out);
                return;
            }
            if (strcmp(e->name, "start_wifi_hotspot") == 0 || strcmp(e->name, "stop_wifi_hotspot") == 0 ||
                strcmp(e->name, "wifi_hotspot_active") == 0 || strcmp(e->name, "set_bluetooth_discoverable") == 0 ||
                strcmp(e->name, "bluetooth_name") == 0) {
                fprintf(g_em->out, "ro_%s(", e->name);
                if (strcmp(e->name, "start_wifi_hotspot") == 0) {
                    if (e->argc > 0) { em_expr(e->args[0], "string"); fputs(", ", g_em->out); }
                    if (e->argc > 1) em_expr(e->args[1], "string");
                } else if (strcmp(e->name, "set_bluetooth_discoverable") == 0) {
                    if (e->argc > 0) em_expr(e->args[0], "bool");
                }
                fputc(')', g_em->out);
                return;
            }
            if (strcmp(e->name, "hostname") == 0) {
                fputs("ro_hostname()", g_em->out);
                return;
            }
            if (is_uuid_builtin(e->name)) {
                fputs("ro_make_uuid()", g_em->out);
                return;
            }
            if (is_webdev_builtin(e->name)) {
                fputs("ro_web_build_page(", g_em->out);
                for (int i = 0; i < e->argc; i++) {
                    if (i) fputs(", ", g_em->out);
                    em_expr(e->args[i], "code");
                }
                fputc(')', g_em->out);
                return;
            }
            if (is_map_builtin(e->name)) {
                if (strcmp(e->name, "make_map") == 0) {
                    fputs("ro_make_map()", g_em->out);
                    return;
                }
                if (strcmp(e->name, "map_keys") == 0) {
                    em_emit_struct_for("[string]");
                    int id = em_tmp();
                    fprintf(g_em->out, "({ struct RoMapKeys __l%d = ro_map_keys((RoMap *)(", id);
                    em_expr(e->args[0], "map");
                    fprintf(g_em->out, ")); struct Arr_string *__a%d = xmalloc(sizeof(struct Arr_string)); __a%d->count = __l%d.count; __a%d->cap = __l%d.count; __a%d->refcount = 1; __a%d->elems = __l%d.items; __a%d; })",
                            id, id, id, id, id, id, id, id, id);
                    return;
                }
                if ((strcmp(e->name, "map_get_or") == 0 || strcmp(e->name, "map_get") == 0) &&
                    expected && (ct_is_int_type(expected) || strcmp(expected, "char") == 0) &&
                    e->argc >= 2 &&
                    (strcmp(e->name, "map_get") == 0 ||
                     (e->argc > 2 && em_infer_type(e->args[2]) &&
                      (ct_is_int_type(em_infer_type(e->args[2])) ||
                       strcmp(em_infer_type(e->args[2]), "char") == 0)))) {
                    fprintf(g_em->out, "ro_%s_i64((RoMap *)(", e->name);
                    em_expr(e->args[0], "map");
                    fputs("), ", g_em->out);
                    em_expr(e->args[1], "string");
                    if (e->argc > 2) {
                        fputs(", ", g_em->out);
                        em_expr(e->args[2], "i64");
                    }
                    fputc(')', g_em->out);
                    return;
                }
                if (strcmp(e->name, "map_put") == 0 && e->argc >= 3) {
                    char *vt2 = em_infer_type(e->args[2]);
                    int signed_int_val = vt2 && ct_is_int_type(vt2) && vt2[0] != 'u';
                    free(vt2);
                    if (signed_int_val) {
                        fprintf(g_em->out, "ro_map_put_i64((RoMap *)(");
                        em_expr(e->args[0], "map");
                        fputs("), ", g_em->out);
                        em_expr(e->args[1], "string");
                        fputs(", ", g_em->out);
                        em_expr(e->args[2], "i64");
                        fputc(')', g_em->out);
                        return;
                    }
                }
                {
                    const char *conv = NULL;
                    if ((strcmp(e->name, "map_get") == 0 || strcmp(e->name, "map_get_or") == 0) &&
                        expected && strcmp(expected, "unknown") != 0 && strcmp(expected, "void") != 0) {
                        if (ct_is_int_type(expected) || strcmp(expected, "char") == 0) conv = "ro_val_as_i64";
                        else if (ct_is_float_type(expected)) conv = "ro_val_as_f64";
                        else if (strcmp(expected, "bool") == 0) conv = "ro_val_as_bool";
                        else if (strcmp(expected, "string") == 0 || strcmp(expected, "code") == 0) conv = "ro_val_as_string";
                    }
                    if (conv) fprintf(g_em->out, "%s(", conv);
                    fprintf(g_em->out, "ro_%s((RoMap *)(", e->name);
                    em_expr(e->args[0], "map");
                    fputc(')', g_em->out);
                    if (e->argc > 1) {
                        fputs(", ", g_em->out);
                        em_expr(e->args[1], "string");
                    }
                    if (e->argc > 2) {
                        fputs(", ", g_em->out);
                        em_boxed(e->args[2]);
                    }
                    fputc(')', g_em->out);
                    if (conv) fputc(')', g_em->out);
                }
                return;
            }
            if (is_compress_builtin(e->name)) {
                fprintf(g_em->out, "ro_%s(", e->name);
                em_expr(e->args[0], "string");
                fputc(')', g_em->out);
                return;
            }
            if (is_http_builtin(e->name)) {
                fprintf(g_em->out, "ro_%s(", e->name);
                for (int i = 0; i < e->argc; i++) {
                    if (i) fputs(", ", g_em->out);
                    em_expr(e->args[i], "string");
                }
                fputc(')', g_em->out);
                return;
            }
            if (is_request_builtin(e->name)) {
                const char *nm = e->name;
                if (strcmp(nm, "make_session") == 0) {
                    fputs("ro_req_make_session()", g_em->out);
                    return;
                }
                if (strcmp(nm, "session_header") == 0) {
                    fputs("ro_req_session_header(", g_em->out);
                    em_expr(e->args[0], "i64");
                    fputs(", ", g_em->out);
                    em_expr(e->args[1], "string");
                    fputs(", ", g_em->out);
                    em_expr(e->args[2], "string");
                    fputc(')', g_em->out);
                    return;
                }
                if (strcmp(nm, "session_timeout") == 0) {
                    fputs("ro_req_session_timeout(", g_em->out);
                    em_expr(e->args[0], "i64");
                    fputs(", ", g_em->out);
                    em_expr(e->args[1], "i64");
                    fputc(')', g_em->out);
                    return;
                }
                int is_sess = strncmp(nm, "session_", 8) == 0;
                int is_send = strcmp(nm, "request_send") == 0 || strcmp(nm, "session_send") == 0;
                const char *verb = NULL;
                int has_body = 0;
                if (!is_send) {
                    const char *v = nm + 8;   /* both prefixes are 8 chars */
                    if (strcmp(v, "get") == 0) verb = "GET";
                    else if (strcmp(v, "delete") == 0) verb = "DELETE";
                    else if (strcmp(v, "head") == 0) verb = "HEAD";
                    else if (strcmp(v, "put") == 0) { verb = "PUT"; has_body = 1; }
                    else if (strcmp(v, "patch") == 0) { verb = "PATCH"; has_body = 1; }
                    else { verb = "POST"; has_body = 1; }
                }
                int base = is_sess ? 1 : 0;
                fputs("ro_req_perform(", g_em->out);
                if (is_send) em_expr(e->args[base], "string");
                else fprintf(g_em->out, "\"%s\"", verb);
                fputs(", ", g_em->out);
                em_expr(e->args[base + (is_send ? 1 : 0)], "string");
                fputs(", ", g_em->out);
                if (is_send) {
                    /* interpreter: an empty send body means no body */
                    int bid = em_tmp();
                    fprintf(g_em->out, "({ const char *__rb%d = (", bid);
                    em_expr(e->args[base + 2], "string");
                    fprintf(g_em->out, "); __rb%d[0] ? __rb%d : NULL; })", bid, bid);
                } else if (has_body) {
                    em_expr(e->args[base + 1], "string");
                } else {
                    fputs("NULL", g_em->out);
                }
                fputs(", 0, 0, ", g_em->out);   /* json_body = 0, timeout = 0 */
                if (is_sess) em_expr(e->args[0], "i64");
                else fputs("0", g_em->out);
                fputs(", 0, NULL, NULL, 0, NULL, NULL)", g_em->out);
                return;
            }
            if (is_backend_builtin(e->name)) {
                const char *nm = e->name;
                if (strcmp(nm, "create_backend") == 0) {
                    fputs("ro_backend_create()", g_em->out);
                    return;
                }
                if (strcmp(nm, "backend_get") == 0) {
                    fputs("ro_http_get(", g_em->out);
                    em_expr(e->args[0], "string");
                    fputc(')', g_em->out);
                    return;
                }
                if (strcmp(nm, "backend_post") == 0) {
                    fputs("ro_http_post(", g_em->out);
                    em_expr(e->args[0], "string");
                    fputs(", ", g_em->out);
                    em_expr(e->args[1], "string");
                    fputc(')', g_em->out);
                    return;
                }
                if (strcmp(nm, "backend_status") == 0) {
                    fputs("ro_http_status(", g_em->out);
                    em_expr(e->args[0], "string");
                    fputc(')', g_em->out);
                    return;
                }
                if (strcmp(nm, "on_get") == 0 || strcmp(nm, "on_post") == 0 ||
                    strcmp(nm, "on_put") == 0 || strcmp(nm, "on_delete") == 0 ||
                    strcmp(nm, "on_patch") == 0) {
                    const char *method =
                        strcmp(nm, "on_get") == 0 ? "GET" :
                        strcmp(nm, "on_post") == 0 ? "POST" :
                        strcmp(nm, "on_put") == 0 ? "PUT" :
                        strcmp(nm, "on_delete") == 0 ? "DELETE" : "PATCH";
                    em_emit_struct_for("() -> void");
                    fputs("ro_backend_on(ro_backend_from_i64(", g_em->out);
                    em_expr(e->args[0], "i64");
                    fprintf(g_em->out, "), \"%s\", ", method);
                    em_expr(e->args[1], "string");
                    fputs(", (void *)(", g_em->out);
                    em_expr(e->args[2], "() -> void");
                    fputs("))", g_em->out);
                    return;
                }
                if (strcmp(nm, "on_route") == 0) {
                    em_emit_struct_for("() -> void");
                    fputs("ro_backend_on(ro_backend_from_i64(", g_em->out);
                    em_expr(e->args[0], "i64");
                    fputs("), ", g_em->out);
                    em_expr(e->args[1], "string");
                    fputs(", ", g_em->out);
                    em_expr(e->args[2], "string");
                    fputs(", (void *)(", g_em->out);
                    em_expr(e->args[3], "() -> void");
                    fputs("))", g_em->out);
                    return;
                }
                if (strcmp(nm, "on_not_found") == 0) {
                    em_emit_struct_for("() -> void");
                    fputs("ro_backend_on_not_found(ro_backend_from_i64(", g_em->out);
                    em_expr(e->args[0], "i64");
                    fputs("), (void *)(", g_em->out);
                    em_expr(e->args[1], "() -> void");
                    fputs("))", g_em->out);
                    return;
                }
                if (strcmp(nm, "reply_json") == 0) {
                    /* Fast path: a json literal with plain keys is
                     * serialized straight into a scratch buffer (string
                     * values escaped in place) instead of building and
                     * freeing a RoJson tree per reply. Anything else
                     * takes the general tree path below. */
                    Expr *jv = e->args[1];
                    int fast = 0;
                    if (jv->kind == EX_JSONLIT) {
                        fast = 1;
                        if (jv->op == T_LBRACE) {
                            for (int i = 0; i < jv->argc && fast; i++) {
                                const char *k = jv->json_keys ? jv->json_keys[i] : NULL;
                                if (!k) { fast = 0; break; }
                                for (const char *kp = k; *kp; kp++) {
                                    unsigned char kc = (unsigned char)*kp;
                                    if (!(isalnum(kc) || kc == '_' || kc == '-')) { fast = 0; break; }
                                }
                            }
                        }
                    }
                    if (fast) {
                        int id = em_tmp();
                        int is_obj = (jv->op == T_LBRACE);
                        fprintf(g_em->out, "({ StrBuf __jb%d = {0}; sb_puts(&__jb%d, \"%s\"); ",
                                id, id, is_obj ? "{" : "[");
                        for (int i = 0; i < jv->argc; i++) {
                            if (i) fprintf(g_em->out, "sb_puts(&__jb%d, \",\"); ", id);
                            if (is_obj) fprintf(g_em->out, "sb_puts(&__jb%d, \"\\\"%s\\\":\"); ", id, jv->json_keys[i]);
                            {
                                char *vt = em_infer_type(jv->args[i]);
                                if (strcmp(vt, "string") == 0 || strcmp(vt, "code") == 0) {
                                    fprintf(g_em->out, "ro_be_json_escape_into(&__jb%d, (", id);
                                    em_expr(jv->args[i], "string");
                                    fputs(")); ", g_em->out);
                                } else {
                                    fprintf(g_em->out, "{ RoJson *__jvT%d = (", id);
                                    em_emit_json_tree_of(jv->args[i]);
                                    fprintf(g_em->out, "); char *__jvS%d = ro_json_serialize(__jvT%d, 0); ro_json_release(__jvT%d); sb_puts(&__jb%d, __jvS%d); free(__jvS%d); } ", id, id, id, id, id, id);
                                }
                                free(vt);
                            }
                        }
                        fprintf(g_em->out, "sb_puts(&__jb%d, \"%s\"); ro_backend_reply_json_text(", id, is_obj ? "}" : "]");
                        em_expr(e->args[0], "i64");
                        fprintf(g_em->out, ", __jb%d.buf ? __jb%d.buf : \"\"); free(__jb%d.buf); })", id, id, id);
                        return;
                    }
                    int id = em_tmp();
                    fprintf(g_em->out, "({ RoJson *__jt%d = (", id);
                    em_emit_json_tree_of(e->args[1]);
                    fprintf(g_em->out, "); char *__js%d = ro_json_serialize(__jt%d, 0); ro_json_release(__jt%d); ro_backend_reply_json_text(", id, id, id);
                    em_expr(e->args[0], "i64");
                    fprintf(g_em->out, ", __js%d); free(__js%d); })", id, id);
                    return;
                }
                {
                    /* Remaining builtins share the shape
                     * ro_backend_<name>(app?, args...); the C helper
                     * names mirror the RoLang names after that prefix,
                     * except listen_on -> ro_backend_listen. */
                    const char *cnm = nm;
                    if (strcmp(nm, "listen_on") == 0) cnm = "listen";
                    int takes_app = strcmp(nm, "add_health_check") == 0 ||
                        strcmp(nm, "serve_files") == 0 || strcmp(nm, "allow_any_origin") == 0 ||
                        strcmp(nm, "log_requests") == 0 || strcmp(nm, "require_api_key") == 0 ||
                        strcmp(nm, "limit_requests") == 0 || strcmp(nm, "limit_body") == 0 ||
                        strcmp(nm, "listen_on") == 0 || strcmp(nm, "serve_requests") == 0;
                    fprintf(g_em->out, "ro_backend_%s(", cnm);
                    for (int i = 0; i < e->argc; i++) {
                        if (i) fputs(", ", g_em->out);
                        if (takes_app && i == 0) {
                            fputs("ro_backend_from_i64(", g_em->out);
                            em_expr(e->args[i], "i64");
                            fputc(')', g_em->out);
                        } else if (strcmp(nm, "require_api_key") == 0 ||
                                   strcmp(nm, "serve_files") == 0 ||
                                   strcmp(nm, "reply_redirect") == 0 ||
                                   strcmp(nm, "reply_header") == 0 ||
                                   (i == 1 && (strcmp(nm, "reply_text") == 0 ||
                                               strcmp(nm, "reply_error") == 0)) ||
                                   strncmp(nm, "request_", 8) == 0) {
                            em_expr(e->args[i], "string");
                        } else {
                            em_expr(e->args[i], "i64");
                        }
                    }
                    fputc(')', g_em->out);
                    return;
                }
            }
            if (is_regex_builtin(e->name)) {
                if (strcmp(e->name, "regex_match") == 0) {
                    fputs("ro_regex_match(", g_em->out);
                    em_expr(e->args[0], "string");
                    fputs(", ", g_em->out);
                    em_expr(e->args[1], "string");
                    fprintf(g_em->out, ", \"%s\", %d)", g_entry_path ? g_entry_path : "", e->line);
                    return;
                }
                em_emit_struct_for("[string]");
                int id = em_tmp();
                fprintf(g_em->out, "({ struct RoStrList __l%d = ro_%s(", id, e->name);
                em_expr(e->args[0], "string");
                fputs(", ", g_em->out);
                em_expr(e->args[1], "string");
                fprintf(g_em->out, ", \"%s\", %d); struct Arr_string *__a%d = xmalloc(sizeof(struct Arr_string)); __a%d->count = __l%d.count; __a%d->cap = __l%d.count; __a%d->refcount = 1; __a%d->elems = __l%d.items; __a%d; })",
                        g_entry_path ? g_entry_path : "", e->line, id, id, id, id, id, id, id, id, id);
                return;
            }
            if (is_io_builtin(e->name)) {
                fputs(e->name, g_em->out);
                fputc('(', g_em->out);
                for (int i = 0; i < e->argc; i++) {
                    if (i) fputs(", ", g_em->out);
                    em_expr(e->args[i], "string");
                }
                fputc(')', g_em->out);
                return;
            }
            if (strcmp(e->name, "ex_cmd") == 0 || strcmp(e->name, "ex_lang") == 0 ||
                strcmp(e->name, "ex_cmd_&_lang") == 0) {
                int mode = strcmp(e->name, "ex_lang") == 0 ? 1 : 0;
                int base = em_tmp();
                if (e->argc == 1 && e->args[0]->kind == EX_ARRAY) {
                    Expr *arr = e->args[0];
                    fputs("({ ", g_em->out);
                    for (int i = 0; i < arr->argc; i++) {
                        fprintf(g_em->out, "char* __s%d_%d = ", base, i);
                        em_expr(arr->args[i], "string");
                        fputs("; ", g_em->out);
                    }
                    fprintf(g_em->out, "char __flags%d[] = \"", base);
                    for (int i = 0; i < arr->argc; i++)
                        fputc(arr->args[i]->kind == EX_STRING && arr->args[i]->err_kind &&
                              strcmp(arr->args[i]->err_kind, "langfile") == 0 ? 'L' : 'C',
                              g_em->out);
                    fprintf(g_em->out, "\"; char *__argv%d[] = {", base);
                    for (int i = 0; i < arr->argc; i++)
                        fprintf(g_em->out, "%s__s%d_%d", i ? "," : "", base, i);
                    fprintf(g_em->out, "}; int64_t __res%d = ro_ex_dispatch(__argv%d, %d, __flags%d, %d, ",
                            base, base, arr->argc, base, mode);
                    em_c_string(g_entry_path ? g_entry_path : "");
                    fprintf(g_em->out, ", %d); ", e->line);
                    for (int i = 0; i < arr->argc; i++) {
                        if (!em_is_owned_temp(arr->args[i])) continue;
                        char tb[64];
                        snprintf(tb, sizeof tb, "__s%d_%d", base, i);
                        em_emit_temp_release("string", tb);
                    }
                    fprintf(g_em->out, "__res%d; })", base);
                    return;
                }
                if (e->argc == 1) {
                    char *at = em_infer_type(e->args[0]);
                    if (at && em_is_array_type(at)) {
                        em_emit_struct_for(at);
                        fputs("({ ", g_em->out);
                        fprintf(g_em->out, "struct %s *__arr%d = ",
                                em_array_struct_name(at), base);
                        em_expr(e->args[0], at);
                        fprintf(g_em->out, "; int64_t __res%d = ro_ex_dispatch((char **)__arr%d->elems, __arr%d->count, NULL, %d, ",
                                base, base, base, mode);
                        em_c_string(g_entry_path ? g_entry_path : "");
                        fprintf(g_em->out, ", %d); ", e->line);
                        if (em_is_owned_temp(e->args[0])) {
                            char tb[64];
                            snprintf(tb, sizeof tb, "__arr%d", base);
                            em_emit_temp_release(at, tb);
                        }
                        fprintf(g_em->out, "__res%d; })", base);
                        free(at);
                        return;
                    }
                    free(at);
                }
                fputs("({ ", g_em->out);
                for (int i = 0; i < e->argc; i++) {
                    fprintf(g_em->out, "char* __s%d_%d = ", base, i);
                    em_expr(e->args[i], "string");
                    fputs("; ", g_em->out);
                }
                fprintf(g_em->out, "char __flags%d[] = \"", base);
                for (int i = 0; i < e->argc; i++)
                    fputc(e->args[i]->kind == EX_STRING && e->args[i]->err_kind &&
                          strcmp(e->args[i]->err_kind, "langfile") == 0 ? 'L' : 'C',
                          g_em->out);
                fprintf(g_em->out, "\"; char *__argv%d[] = {", base);
                for (int i = 0; i < e->argc; i++)
                    fprintf(g_em->out, "%s__s%d_%d", i ? "," : "", base, i);
                fprintf(g_em->out, "}; int64_t __res%d = ro_ex_dispatch(__argv%d, %d, __flags%d, %d, ",
                        base, base, e->argc, base, mode);
                em_c_string(g_entry_path ? g_entry_path : "");
                fprintf(g_em->out, ", %d); ", e->line);
                for (int i = 0; i < e->argc; i++) {
                    if (!em_is_owned_temp(e->args[i])) continue;
                    char tb[64];
                    snprintf(tb, sizeof tb, "__s%d_%d", base, i);
                    em_emit_temp_release("string", tb);
                }
                fprintf(g_em->out, "__res%d; })", base);
                return;
            }
            {
                ClassDef *cd = find_class(e->name);
                FuncDef *fn = find_function(e->name);
                if (cd && !fn) cd = em_resolve_ctor_class(e->name, e);
                if (cd && !fn) {
                    em_emit_struct_for(cd->name);
                    int base = em_tmp();
                    FieldDef **allf = NULL;
                    int nallf = class_all_fields(cd, &allf);
                    fputs("({ ", g_em->out);
                    for (int i = 0; i < e->argc; i++) {
                        const char *ft = i < nallf ? allf[i]->decl_type : "unknown";
                        char *at = em_infer_type(e->args[i]);
                        em_emit_struct_for(ft);
                        fprintf(g_em->out, "%s%s __a%d_%d = ",
                                i ? "; " : "", em_ctype(ft), base, i);
                        em_expr(e->args[i], ft);
                        /* alias argument: the field takes its own ref */
                        if (em_is_owned_type(ft) && em_is_alias_expr(e->args[i])) {
                            if (em_is_result_type(ft)) {
                                char *sn = em_result_struct_name(ft);
                                fprintf(g_em->out, "; ro_retain_%s(&__a%d_%d)", sn, base, i);
                                free(sn);
                            } else {
                                char eb[64];
                                snprintf(eb, sizeof eb, "__a%d_%d", base, i);
                                char *rc = em_retain_call(ft, eb);
                                if (rc) { fprintf(g_em->out, "; %s", rc); free(rc); }
                            }
                        }
                        free(at);
                    }
                    free(allf);
                    if (e->argc) fputs("; ", g_em->out);
                    fprintf(g_em->out, "ro_ctor_%s(", em_type_suffix(cd->name));
                    for (int i = 0; i < e->argc; i++)
                        fprintf(g_em->out, "%s__a%d_%d", i ? ", " : "", base, i);
                    fputs("); })", g_em->out);
                    return;
                }
                if (fn && fn->type_param_count > 0) fn = em_resolve_generic_fn(fn, e);
                if (!fn && !cd) {
                    const char *vt = em_var_type(e->name);
                    if (vt && em_is_fn_type(vt)) {
                        em_emit_invoke_through(vt, e, NULL, e->name);
                        return;
                    }
                }
                {
                    int base = em_tmp();
                    const char *rets = (fn && fn->ret_type) ? fn->ret_type : "void";
                    int isvoid = strcmp(rets, "void") == 0;
                    char **eff = xmalloc(sizeof(char *) * (size_t)(e->argc > 0 ? e->argc : 1));
                    int *relf = xmalloc(sizeof(int) * (size_t)(e->argc > 0 ? e->argc : 1));
                    int nrel = 0;
                    for (int i = 0; i < e->argc; i++) {
                        const char *pt = (fn && i < fn->param_count) ? fn->param_types[i] : NULL;
                        char *at = em_infer_type(e->args[i]);
                        eff[i] = xstrdup(pt ? pt : at);
                        relf[i] = em_arg_temp_released(pt, e->args[i]);
                        if (relf[i]) nrel++;
                        free(at);
                    }
                    fputs("({ ", g_em->out);
                    for (int i = 0; i < e->argc; i++) {
                        const char *pt = (fn && i < fn->param_count) ? fn->param_types[i] : NULL;
                        em_emit_struct_for(eff[i]);
                        fprintf(g_em->out, "%s%s __a%d_%d = ",
                                i ? "; " : "", em_ctype(eff[i]), base, i);
                        em_expr(e->args[i], pt);
                    }
                    if (e->argc) fputs("; ", g_em->out);
                    if (nrel && !isvoid) fprintf(g_em->out, "%s __res%d = ", em_ctype(rets), base);
                    {
                        int use_impl = g_em->cur_depth_reg && fn &&
                                       em_is_plain_depth_fn(fn);
                        if (use_impl) {
                            em_fn_cname_impl(fn->name, g_em->out);
                            fputs("(__ro_depth + 1", g_em->out);
                        } else {
                            em_fn_cname(fn ? fn->name : e->name, g_em->out);
                            fputc('(', g_em->out);
                        }
                        for (int i = 0; i < e->argc; i++)
                            fprintf(g_em->out, "%s__a%d_%d", (i || use_impl) ? ", " : "", base, i);
                    }
                    fputs("); ", g_em->out);
                    if (nrel) {
                        for (int i = 0; i < e->argc; i++) {
                            if (!relf[i]) continue;
                            char tb[64];
                            snprintf(tb, sizeof tb, "__a%d_%d", base, i);
                            em_emit_temp_release(eff[i], tb);
                        }
                        if (!isvoid) fprintf(g_em->out, "__res%d; })", base);
                        else fputs("(void)0; })", g_em->out);
                    } else {
                        fputs("})", g_em->out);
                    }
                    for (int i = 0; i < e->argc; i++) free(eff[i]);
                    free(eff);
                    free(relf);
                    return;
                }
            }
        }
        case EX_PRINT: {
            const char *out = (e->name[0] == 'e') ? "stderr" : "stdout";
            int newline = print_builtin_newline(e->name) || e->err_kind != NULL;
            if (e->argc == 0) {
                fputs("({ ro_fmt_die(\"prt_ needs at least a format string\"); 0; })", g_em->out);
                return;
            }
            if (em_try_fast_print(e, out, newline)) return;
            /* Pre-evaluate boxed args into temporaries, left-to-right,
             * so C's unspecified argument order can't reorder reads
             * (e.g. prt_("{} {}", f(), counter) must match the
             * interpreter, which evaluates strictly left to right). */
            fputs("({ ", g_em->out);
            {
                const char *fmt_handled = NULL;
                int basetmp = em_tmp();
                (void)fmt_handled;
                if (strcmp(e->name, "sprint") == 0)
                    fprintf(g_em->out, "char *__spr%d; ", basetmp);
                for (int i = 1; i < e->argc; i++) {
                    char *at = em_infer_type(e->args[i]);
                    if (i > 1) fputs("; ", g_em->out);
                    else fputs("", g_em->out);
                    if (em_is_owned_type(at)) {
                        /* typed temp so a fresh-owned argument can be
                         * released after printing (below) */
                        const char *aorigin = NULL;
                        char actbuf[600];
                        const char *act = NULL;
                        if (e->args[i]->kind == EX_CLOSURE) {
                            FuncDef *alf = find_function(e->args[i]->name);
                            if (alf && alf->type_param_count > 0) aorigin = alf->name;
                        } else if (e->args[i]->kind == EX_VAR) {
                            aorigin = em_var_gen_origin(e->args[i]->name);
                        }
                        if (aorigin) {
                            em_emit_gencl_struct(aorigin);
                            snprintf(actbuf, sizeof actbuf, "struct GenCl_%s *", aorigin);
                            act = actbuf;
                        } else {
                            em_emit_struct_for(at);
                            act = em_ctype(at);
                        }
                        fprintf(g_em->out, "%s __a%d = ", act, basetmp + i);
                        em_expr(e->args[i], at);
                        fprintf(g_em->out, "; RoVal __b%d = ", basetmp + i);
                        if (aorigin) {
                            fprintf(g_em->out, "ro_box_gencl(__a%d)", basetmp + i);
                        } else if (em_is_result_type(at)) {
                            char *s = em_result_struct_name(at);
                            fprintf(g_em->out, "ro_box_%s(__a%d)", s, basetmp + i);
                            free(s);
                        } else if (em_is_array_type(at)) {
                            char *s = em_array_struct_name(at);
                            fprintf(g_em->out, "ro_box_%s(__a%d)", s, basetmp + i);
                            free(s);
                        } else if (em_is_fn_type(at)) {
                            char *s = em_closure_struct_name(at);
                            fprintf(g_em->out, "ro_box_%s(__a%d)", s, basetmp + i);
                            free(s);
                        } else if (strcmp(at, "string") == 0 || strcmp(at, "code") == 0) {
                            fprintf(g_em->out, "ro_str(__a%d)", basetmp + i);
                        } else if (strcmp(at, "map") == 0) {
                            fprintf(g_em->out, "ro_box_map((RoMap*)__a%d)", basetmp + i);
                        } else if (strcmp(at, "response") == 0) {
                            fprintf(g_em->out, "ro_box_response((RoResponse*)__a%d)", basetmp + i);
                        } else if (strcmp(at, "json") == 0) {
                            fprintf(g_em->out, "ro_box_json((RoJson*)__a%d)", basetmp + i);
                        } else if (strcmp(at, "job") == 0) {
                            fprintf(g_em->out, "ro_box_job((RoJob*)__a%d)", basetmp + i);
                        } else if (strcmp(at, "lock") == 0) {
                            fprintf(g_em->out, "ro_box_lock((RoLock*)__a%d)", basetmp + i);
                        } else if (strcmp(at, "event") == 0) {
                            fprintf(g_em->out, "ro_box_event((RoEvent*)__a%d)", basetmp + i);
                        } else if (strcmp(at, "semaphore") == 0) {
                            fprintf(g_em->out, "ro_box_sem((RoSem*)__a%d)", basetmp + i);
                        } else if (strcmp(at, "condition") == 0) {
                            fprintf(g_em->out, "ro_box_cond((RoCond*)__a%d)", basetmp + i);
                        } else if (strcmp(at, "barrier") == 0) {
                            fprintf(g_em->out, "ro_box_barrier((RoBarrier*)__a%d)", basetmp + i);
                        } else if (strcmp(at, "queue") == 0) {
                            fprintf(g_em->out, "ro_box_queue((RoQueue*)__a%d)", basetmp + i);
                        } else if (strcmp(at, "shared") == 0) {
                            fprintf(g_em->out, "ro_box_shared((RoShared*)__a%d)", basetmp + i);
                        } else if (strcmp(at, "hasher") == 0) {
                            fprintf(g_em->out, "ro_box_hasher((RoHash*)__a%d)", basetmp + i);
                        } else if (find_enum_fwd(at)) {
                            fprintf(g_em->out, "ro_box_Enum_%s(__a%d)", em_type_suffix(at), basetmp + i);
                        } else {
                            fprintf(g_em->out, "ro_box_Class_%s(__a%d)", em_type_suffix(at), basetmp + i);
                        }
                    } else {
                        fprintf(g_em->out, "RoVal __b%d = ", basetmp + i);
                        em_boxed(e->args[i]);
                    }
                    free(at);
                }
                if (e->argc > 1) fputs("; ", g_em->out);
                if (e->err_kind && e->fatal)
                    fprintf(g_em->out, "ro_eprt_%s_fatal(%s, %d, ", e->err_kind, out, newline);
                else if (e->err_kind)
                    fprintf(g_em->out, "ro_eprt_%s(%s, %d, ", e->err_kind, out, newline);
                else if (e->fatal)
                    fprintf(g_em->out, "ro_eprt_unknown_fatal(%s, %d, ", out, newline);
                else if (strcmp(e->name, "sprint") == 0)
                    fprintf(g_em->out, "__spr%d = ro_sprint(", basetmp);
                else
                    fprintf(g_em->out, "ro_prt(%s, %d, ", out, newline);
                em_c_string(g_entry_path ? g_entry_path : "");
                fprintf(g_em->out, ", %d, ", e->line);
                em_expr(e->args[0], "string");
                fprintf(g_em->out, ", %d", e->argc - 1);
                for (int i = 1; i < e->argc; i++)
                    fprintf(g_em->out, ", __b%d", basetmp + i);
                fputs("); ", g_em->out);
                /* Release fresh-owned argument temporaries. */
                for (int i = 1; i < e->argc; i++) {
                    char *at = em_infer_type(e->args[i]);
                    if (at && em_is_owned_type(at) && em_produces_owned(e->args[i])) {
                        char ab[64];
                        snprintf(ab, sizeof ab, "__a%d", basetmp + i);
                        const char *aorigin2 = NULL;
                        if (e->args[i]->kind == EX_CLOSURE) {
                            FuncDef *alf = find_function(e->args[i]->name);
                            if (alf && alf->type_param_count > 0) aorigin2 = alf->name;
                        }
                        if (aorigin2) {
                            fprintf(g_em->out, "ro_release_GenCl_%s(%s); ", aorigin2, ab);
                        } else {
                            char *rel = em_release_call(at, ab);
                            if (rel) { fprintf(g_em->out, "%s; ", rel); free(rel); }
                        }
                        if (em_is_result_type(at))
                            fprintf(g_em->out, "free(__b%d.ptr); ", basetmp + i);
                    }
                    free(at);
                }
                if (strcmp(e->name, "sprint") == 0)
                    fprintf(g_em->out, "__spr%d; ", basetmp);
                fputs("})", g_em->out);
            }
            return;
        }
        case EX_TRY: {
            char *bt = em_infer_type(e->left);
            int id = em_tmp();
            fprintf(g_em->out, "({ struct %s __t%d = ", em_result_struct_name(bt), id);
            em_expr(e->left, bt);
            fprintf(g_em->out, "; if (!__t%d.ok) { __prop_kind = __t%d.kind; __prop_msg = __t%d.message; ro_str_retain(__prop_msg); goto __cleanup_err; } __t%d.val; })",
                    id, id, id, id);
            return;
        }
    }
    fputs("0", g_em->out);
}

/* Wrapper adding numeric conversion casts around the raw emission. */
static void em_expr(Expr *e, const char *expected) {
    char *t = em_infer_type(e);
    /* JSON conversions: json -> scalar/text (dynamic), and plain
     * serializable values -> json tree. */
    if (expected && t && strcmp(expected, "json") == 0 &&
        strcmp(t, "json") != 0 && em_json_serializable_type(t)) {
        em_emit_json_tree_of(e);
        free(t);
        return;
    }
    if (expected && t && strcmp(t, "json") == 0 && strcmp(expected, "json") != 0 &&
        strcmp(expected, "unknown") != 0 && strcmp(expected, "void") != 0) {
        const char *fn = NULL;
        if (ct_is_int_type(expected) || strcmp(expected, "char") == 0)
            fn = strcmp(expected, "char") == 0 ? "ro_json_as_char" : "ro_json_as_i64";
        else if (ct_is_float_type(expected)) fn = "ro_json_as_f64";
        else if (strcmp(expected, "bool") == 0) fn = "ro_json_as_bool";
        else if (strcmp(expected, "string") == 0 || strcmp(expected, "code") == 0)
            fn = "ro_json_as_string";
        if (fn) {
            fprintf(g_em->out, "%s((RoJson *)(", fn);
            em_expr_raw(e, "json");
            fputs("))", g_em->out);
            free(t);
            return;
        }
    }
    int cast = expected && t && strcmp(t, expected) != 0 &&
               ct_is_numeric(t) && ct_is_numeric(expected);
    if (cast) fprintf(g_em->out, "(%s)(", em_ctype(expected));
    em_expr_raw(e, expected);
    if (cast) fputc(')', g_em->out);
    free(t);
}

/* ------------------------------------------------------------------ */
/* Statements                                                          */
/* ------------------------------------------------------------------ */

static void em_stmt(Stmt *s);
static void em_block(Stmt *block);

static void em_block(Stmt *block) {
    em_var_push_scope();
    em_line("{");
    g_em->indent++;
    for (int i = 0; i < block->count; i++) em_stmt(block->stmts[i]);
    /* Release this block's ref-typed locals at scope exit (loop
     * bodies re-run this per iteration). */
    {
        int omark = g_em->var_mark_depth > 0
            ? g_em->owned_marks[g_em->var_mark_depth - 1] : g_em->owned_count;
        for (int i = g_em->owned_count - 1; i >= omark; i--) {
            char *rel = em_owned_release_call(i);
            if (rel) {
                char *stmt = xmalloc(strlen(rel) + 2);
                sprintf(stmt, "%s;", rel);
                em_line(stmt);
                free(stmt);
                free(rel);
            }
        }
    }
    g_em->indent--;
    em_line("}");
    em_var_pop_scope();
}

static const char *em_compound_suffix(TokType op) {
    switch (op) {
        case T_PLUSEQ: return "+=";
        case T_MINUSEQ: return "-=";
        case T_STAREQ: return "*=";
        case T_SLASHEQ: return "/=";
        case T_PERCENTEQ: return "%=";
        case T_ANDEQ: return "&="; case T_OREQ: return "|=";
        case T_XOREQ: return "^=";
        default: return "=";
    }
}

/* Inline (no trailing ';') simple statement, for for-init/post. */

/* Literal-format fast path for prt_/prt/sprint with plain {}
 * placeholders: emit segment appends + typed formatters into a
 * StrBuf directly (no runtime format parsing, no memstream).
 * Returns 1 if handled (any particle of doubt -> generic path). */
/* Fast print/sprint: when the format is a compile-time literal and
 * every placeholder spec maps exactly onto one printf conversion,
 * emit a single snprintf into a stack buffer (heap only on overflow)
 * instead of the generic RoVal runtime (which parses the format and
 * allocs per argument on every call). Anything printf cannot express
 * with identical semantics (binary/octal, string precision, char
 * args, zero-pad+precision on integers, signed hex with zero-pad)
 * bails to the generic path, which remains the semantic reference. */
enum { FF_LL, FF_LLU, FF_DBL, FF_BOOL, FF_STR, FF_HEXBUF };
typedef struct { int kind, hex_upper, hex_alt, hex_prec, width, zero, prec, type; } FmtFastArg;

static int em_try_fast_print(Expr *e, const char *out, int newline) {
    int is_sprint = strcmp(e->name, "sprint") == 0;
    if (!is_sprint && strcmp(e->name, "prt_") != 0 && strcmp(e->name, "prt") != 0 &&
        !e->err_kind) return 0;
    if (e->argc < 1 || e->args[0]->kind != EX_STRING) return 0;
    const char *fmt = e->args[0]->str_val ? e->args[0]->str_val : "";
    int nargs = e->argc - 1;
    FmtFastArg *fa = nargs > 0 ? xmalloc(sizeof(FmtFastArg) * (size_t)nargs) : NULL;
    StrBuf cfmt = {0};
    if (e->err_kind) { sb_puts(&cfmt, "error["); sb_puts(&cfmt, e->err_kind); sb_puts(&cfmt, "]: "); }
    else if (e->fatal) sb_puts(&cfmt, "error[unknown]: ");
    /* Literal segments for the memcpy-chain path (string-only formats
     * skip snprintf entirely: segments and boxed args are memcpy'd). */
    StrBuf curseg = {0};
    char **segs = xmalloc(sizeof(char *) * (size_t)(nargs + 1));
    size_t *seglens = xmalloc(sizeof(size_t) * (size_t)(nargs + 1));
    int nseg = 0;
    size_t lit_total = 0;
    int all_str_simple = 1;
    if (e->err_kind) { sb_puts(&curseg, "error["); sb_puts(&curseg, e->err_kind); sb_puts(&curseg, "]: "); }
    else if (e->fatal) sb_puts(&curseg, "error[unknown]: ");
    int okall = 1, nph = 0;
    for (size_t i = 0; fmt[i] && okall; ) {
        if (fmt[i] == '{' && fmt[i + 1] == '{') { sb_putc(&cfmt, '{'); sb_putc(&curseg, '{'); i += 2; continue; }
        if (fmt[i] == '}' && fmt[i + 1] == '}') { sb_putc(&cfmt, '}'); sb_putc(&curseg, '}'); i += 2; continue; }
        if (fmt[i] == '}') { okall = 0; break; }
        if (fmt[i] != '{') {
            if (fmt[i] == '%') sb_putc(&cfmt, '%');
            sb_putc(&cfmt, fmt[i]);
            sb_putc(&curseg, fmt[i]);
            i++;
            continue;
        }
        size_t j = i + 1;
        while (fmt[j] && fmt[j] != '}') j++;
        if (!fmt[j]) { okall = 0; break; }
        const char *s = fmt + i + 1, *send = fmt + j;
        if (s < send && *s == ':') s++;
        int alt = 0, zero = 0, width = 0, prec = -1;
        char type = 0;
        if (s < send && *s == '#') { alt = 1; s++; }
        if (s < send && *s == '0' && s + 1 < send && isdigit((unsigned char)s[1])) { zero = 1; s++; }
        if (s < send && isdigit((unsigned char)*s)) {
            while (s < send && isdigit((unsigned char)*s)) { width = width * 10 + (*s - '0'); s++; }
        }
        if (s < send && *s == '.') {
            s++; prec = 0;
            while (s < send && isdigit((unsigned char)*s)) { prec = prec * 10 + (*s - '0'); s++; }
        }
        if (s < send) {
            if (s + 1 == send && strchr("xXbofeE", *s)) type = *s;
            else { okall = 0; break; }
        }
        nph++;
        if (nph > nargs) { okall = 0; break; }
        int ai = nph - 1;
        char *at = em_infer_type(e->args[ai + 1]);
        int is_sint = at && ct_is_int_type(at) && at[0] != 'u';
        int is_uint = at && ct_is_int_type(at) && at[0] == 'u';
        int is_float = at && ct_is_float_type(at);
        int is_bool = at && strcmp(at, "bool") == 0;
        int is_str = at && (strcmp(at, "string") == 0 || strcmp(at, "code") == 0);
        int is_num = is_sint || is_uint || is_float;
        char spec[64];
        char wbuf[16] = "", pbuf[16] = "";
        if (width > 0) snprintf(wbuf, sizeof wbuf, "%d", width);
        if (prec >= 0) snprintf(pbuf, sizeof pbuf, ".%d", prec);
        fa[ai].hex_upper = fa[ai].hex_alt = 0; fa[ai].hex_prec = prec;
        if (type == 'b' || type == 'o') okall = 0;
        else if (type == 'x' || type == 'X') {
            if (is_uint) {
                if (zero && prec >= 0) okall = 0;
                else {
                    snprintf(spec, sizeof spec, "%%%s%s%s%sll%c", alt ? "#" : "",
                             zero ? "0" : "", wbuf, pbuf, type);
                    fa[ai].kind = FF_LLU;
                    fa[ai].hex_upper = (type == 'X');
                    fa[ai].hex_alt = alt;
                }
            } else if (is_sint && !zero) {
                /* sign+magnitude like the generic radix formatter; width
                 * pads with spaces (printf %Ns right-aligns), zero-pad
                 * falls back above */
                snprintf(spec, sizeof spec, "%%%ss", wbuf);
                fa[ai].kind = FF_HEXBUF;
                fa[ai].hex_upper = (type == 'X');
                fa[ai].hex_alt = alt;
            } else okall = 0;
        } else if (type == 'f' || type == 'e' || type == 'E') {
            if (!is_num) okall = 0;
            else {
                snprintf(spec, sizeof spec, "%%%s%s%s%c", zero ? "0" : "",
                         wbuf, prec >= 0 ? pbuf : ".6", type);
                fa[ai].kind = FF_DBL;
            }
        } else if (is_float) {
            if (prec >= 0)
                snprintf(spec, sizeof spec, "%%%s%s%sf", zero ? "0" : "", wbuf, pbuf);
            else
                snprintf(spec, sizeof spec, "%%%s%s.15g", zero ? "0" : "", wbuf);
            fa[ai].kind = FF_DBL;
        } else if (is_sint || is_uint) {
            if (zero && prec >= 0) okall = 0;
            else {
                snprintf(spec, sizeof spec, "%%%s%s%s%s", zero ? "0" : "",
                         wbuf, pbuf, is_uint ? "llu" : "lld");
                fa[ai].kind = is_uint ? FF_LLU : FF_LL;
            }
        } else if (is_bool) {
            snprintf(spec, sizeof spec, width > 0 ? "%%-%ds" : "%%s", width);
            fa[ai].kind = FF_BOOL;
        } else if (is_str) {
            if (prec >= 0) okall = 0;
            else {
                snprintf(spec, sizeof spec, width > 0 ? "%%-%ds" : "%%s", width);
                fa[ai].kind = FF_STR;
            }
        } else okall = 0;
        fa[ai].width = width; fa[ai].zero = zero; fa[ai].prec = prec; fa[ai].type = type;
        if (okall) sb_puts(&cfmt, spec);
        if (okall && !(fa[ai].kind == FF_STR && width == 0 && prec < 0 && type == 0))
            all_str_simple = 0;
        segs[nseg] = curseg.buf ? curseg.buf : xstrdup("");
        seglens[nseg] = curseg.len;
        lit_total += curseg.len;
        nseg++;
        memset(&curseg, 0, sizeof curseg);
        free(at);
        i = j + 1;
    }
    if (!is_sprint && newline) { sb_putc(&cfmt, '\n'); sb_putc(&curseg, '\n'); }   /* one fwrite, not fwrite+fputc */
    segs[nseg] = curseg.buf ? curseg.buf : xstrdup("");
    seglens[nseg] = curseg.len;
    lit_total += curseg.len;
    nseg++;
    if (!okall || nph != nargs) {
        free(cfmt.buf);
        free(fa);
        for (int i2 = 0; i2 < nseg; i2++) free(segs[i2]);
        free(segs);
        free(seglens);
        return 0;
    }
    int id = em_tmp();
    /* printf argument expressions over the __fx temps */
    StrBuf arglist = {0};
    for (int ai = 0; ai < nargs; ai++) {
        char ab[160];
        switch (fa[ai].kind) {
            case FF_LL: snprintf(ab, sizeof ab, "(long long)__fx%d_%d", id, ai + 1); break;
            case FF_LLU: snprintf(ab, sizeof ab, "(unsigned long long)__fx%d_%d", id, ai + 1); break;
            case FF_DBL: snprintf(ab, sizeof ab, "(double)__fx%d_%d", id, ai + 1); break;
            case FF_BOOL: snprintf(ab, sizeof ab, "(__fx%d_%d ? \"true\" : \"false\")", id, ai + 1); break;
            case FF_STR: snprintf(ab, sizeof ab, "(__fx%d_%d ? __fx%d_%d : \"\")", id, ai + 1, id, ai + 1); break;
            default: snprintf(ab, sizeof ab, "__hx%d_%d", id, ai + 1); break;
        }
        sb_puts(&arglist, ", ");
        sb_puts(&arglist, ab);
    }
    fputs("({ ", g_em->out);
    for (int i2 = 1; i2 < e->argc; i2++) {
        char *at = em_infer_type(e->args[i2]);
        fprintf(g_em->out, "%s __fx%d_%d = ", em_ctype(at), id, i2);
        em_expr(e->args[i2], at);
        fputs("; ", g_em->out);
        free(at);
    }
    for (int ai = 0; ai < nargs; ai++)
        if (fa[ai].kind == FF_HEXBUF)
            fprintf(g_em->out, "char __hx%d_%d[40]; ro_fmt_hex_i64(__hx%d_%d, __fx%d_%d, %d, %d, %d); ",
                    id, ai + 1, id, ai + 1, id, ai + 1,
                    fa[ai].hex_upper, fa[ai].hex_alt, fa[ai].hex_prec);
    /* Manual-int path: int/bool/string args formatted into stack
     * temps (no snprintf at all); floats keep the snprintf path. */
    int direct_print = 0;
    int manual_ok = okall && !all_str_simple;
    if (manual_ok) {
        for (int ai = 0; ai < nargs; ai++) {
            int k = fa[ai].kind;
            int okk = (k == FF_LL || k == FF_LLU || k == FF_HEXBUF || k == FF_STR || k == FF_BOOL);
            if (k == FF_DBL && fa[ai].prec <= 20 &&
                (fa[ai].type == 'f' || (fa[ai].type == 0 && fa[ai].prec >= 0)))
                okk = 1;
            if (!okk || fa[ai].width > 100)
                manual_ok = 0;
        }
    }
    if (manual_ok) {
        for (int ai = 0; ai < nargs; ai++) {
            char lb[64], fb[64], ft[64], fl[64], bw[64], bl[64];
            snprintf(lb, sizeof lb, "__ft%d_%d", id, ai + 1);
            snprintf(fb, sizeof fb, "__fx%d_%d", id, ai + 1);
            snprintf(ft, sizeof ft, "__ft%d_%d", id, ai + 1);
            snprintf(fl, sizeof fl, "__fl%d_%d", id, ai + 1);
            snprintf(bw, sizeof bw, "__bw%d_%d", id, ai + 1);
            snprintf(bl, sizeof bl, "__bl%d_%d", id, ai + 1);
            if (fa[ai].kind == FF_LL || fa[ai].kind == FF_HEXBUF) {
                int hex = fa[ai].kind == FF_HEXBUF;
                fprintf(g_em->out, "char %s[128]; int %s = ro_fmt_int_field(%s, (%s < 0 ? (uint64_t)(-(%s + 1)) + 1 : (uint64_t)%s), (%s < 0), %d, %d, %d, %d, %d, %d); ",
                        lb, fl, lb, fb, fb, fb, fb, hex, fa[ai].hex_upper, fa[ai].hex_alt,
                        hex ? 0 : fa[ai].zero, fa[ai].width, fa[ai].prec);
            } else if (fa[ai].kind == FF_LLU) {
                int hex = fa[ai].type == 'x' || fa[ai].type == 'X';
                fprintf(g_em->out, "char %s[128]; int %s = ro_fmt_int_field(%s, (uint64_t)%s, 0, %d, %d, %d, %d, %d, %d); ",
                        lb, fl, lb, fb, hex, fa[ai].hex_upper, fa[ai].hex_alt, fa[ai].zero, fa[ai].width, fa[ai].prec);
            } else if (fa[ai].kind == FF_DBL) {
                int eff_prec = fa[ai].type == 'f' ? (fa[ai].prec < 0 ? 6 : fa[ai].prec) : fa[ai].prec;
                fprintf(g_em->out, "char %s[768]; int %s = ro_fmt_fixed(%s, 768, (double)%s, %d, %d, %d); ",
                        lb, fl, lb, fb, eff_prec, fa[ai].width, fa[ai].zero);
            } else if (fa[ai].kind == FF_BOOL) {
                fprintf(g_em->out, "const char *%s = %s ? \"true\" : \"false\"; int %s = %s ? 4 : 5; char %s[128]; int %s = %s < %d ? %d : %s; memcpy(%s, %s, (size_t)%s); if (%s > %s) memset(%s + %s, ' ', (size_t)(%s - %s)); ",
                        bw, fb, bl, fb, lb, fl, bl, fa[ai].width, fa[ai].width, bl, lb, bw, bl, fl, bl, lb, bl, fl, bl);
            }
        }
        fprintf(g_em->out, "size_t __tot%d = %zu", id, lit_total);
        for (int ai = 0; ai < nargs; ai++) {
            if (fa[ai].kind == FF_STR)
                fprintf(g_em->out, " + (__fx%d_%d ? strlen(__fx%d_%d) : 0)", id, ai + 1, id, ai + 1);
            else
                fprintf(g_em->out, " + (size_t)__fl%d_%d", id, ai + 1);
        }
        fprintf(g_em->out, "; char __fb%d[512]; char *__fpb%d = __fb%d; if (__tot%d >= 512) __fpb%d = xmalloc(__tot%d + 1); char *__p%d = __fpb%d; ",
                id, id, id, id, id, id, id, id);
        for (int si = 0; si < nseg; si++) {
            if (seglens[si] > 0) {
                fputs("memcpy(__p", g_em->out);
                fprintf(g_em->out, "%d, ", id);
                em_c_string(segs[si]);
                fprintf(g_em->out, ", %zu); __p%d += %zu; ", seglens[si], id, seglens[si]);
            }
            if (si < nargs) {
                if (fa[si].kind == FF_STR) {
                    char lb[64], fb[64], sbn[64], pb[64];
                    snprintf(lb, sizeof lb, "__l%d_%d", id, si + 1);
                    snprintf(fb, sizeof fb, "__fx%d_%d", id, si + 1);
                    snprintf(sbn, sizeof sbn, "__sp%d_%d", id, si + 1);
                    snprintf(pb, sizeof pb, "__p%d", id);
                    fprintf(g_em->out, "{ size_t %s = %s ? strlen(%s) : 0; const char *%s = %s ? %s : \"\"; while (%s >= 8) { memcpy(%s, %s, 8); %s += 8; %s += 8; %s -= 8; } while (%s) { *%s++ = *%s++; %s--; } } ",
                            lb, fb, fb, sbn, fb, fb, lb, pb, sbn, pb, sbn, lb, lb, pb, sbn, lb);
                } else {
                    fprintf(g_em->out, "memcpy(__p%d, __ft%d_%d, (size_t)__fl%d_%d); __p%d += __fl%d_%d; ",
                            id, id, si + 1, id, si + 1, id, id, si + 1);
                }
            }
        }
        fprintf(g_em->out, "*__p%d = 0; int __n%d = (int)__tot%d; ", id, id, id);
    } else if (all_str_simple) {
        /* Memcpy chain: sized once from boxed header lengths, one
         * allocation only when the stack buffer is too small. */
        fprintf(g_em->out, "size_t __tot%d = %zu", id, lit_total);
        for (int ai = 0; ai < nargs; ai++)
            fprintf(g_em->out, " + (__fx%d_%d ? strlen(__fx%d_%d) : 0)",
                    id, ai + 1, id, ai + 1);
        fprintf(g_em->out, "; char __fb%d[512]; char *__fpb%d = __fb%d; if (__tot%d >= 512) __fpb%d = xmalloc(__tot%d + 1); char *__p%d = __fpb%d; ",
                id, id, id, id, id, id, id, id);
        for (int si = 0; si < nseg; si++) {
            if (seglens[si] > 0) {
                fputs("memcpy(__p", g_em->out);
                fprintf(g_em->out, "%d, ", id);
                em_c_string(segs[si]);
                fprintf(g_em->out, ", %zu); __p%d += %zu; ", seglens[si], id, seglens[si]);
            }
            if (si < nargs) {
                /* Inline word copy: a runtime-length memcpy is a PLT
                 * call per argument; constant-size chunks inline. */
                char lb[64], fb[64], sbn[64], pb[64];
                snprintf(lb, sizeof lb, "__l%d_%d", id, si + 1);
                snprintf(fb, sizeof fb, "__fx%d_%d", id, si + 1);
                snprintf(sbn, sizeof sbn, "__sp%d_%d", id, si + 1);
                snprintf(pb, sizeof pb, "__p%d", id);
                fprintf(g_em->out, "{ size_t %s = %s ? strlen(%s) : 0; const char *%s = %s ? %s : \"\"; while (%s >= 8) { memcpy(%s, %s, 8); %s += 8; %s += 8; %s -= 8; } while (%s) { *%s++ = *%s++; %s--; } } ",
                        lb, fb, fb, sbn, fb, fb, lb, pb, sbn, pb, sbn, lb, lb, pb, sbn, lb);
            }
        }
        fprintf(g_em->out, "*__p%d = 0; int __n%d = (int)__tot%d; ", id, id, id);
    } else if (!is_sprint) {
        /* Print-to-FILE: one fprintf instead of snprintf-to-stack + fwrite. */
        direct_print = 1;
        fprintf(g_em->out, "fprintf(%s, ", out);
        em_c_string(cfmt.buf ? cfmt.buf : "");
        fprintf(g_em->out, "%s); ", arglist.buf ? arglist.buf : "");
    } else {
        fprintf(g_em->out, "char __fb%d[512]; char *__fpb%d = __fb%d; int __n%d = snprintf(__fb%d, sizeof __fb%d, ",
                id, id, id, id, id, id);
        em_c_string(cfmt.buf ? cfmt.buf : "");
        fprintf(g_em->out, "%s); if (__n%d >= 512) { __fpb%d = xmalloc((size_t)__n%d + 1); snprintf(__fpb%d, (size_t)__n%d + 1, ",
                arglist.buf ? arglist.buf : "", id, id, id, id, id);
        em_c_string(cfmt.buf ? cfmt.buf : "");
        fprintf(g_em->out, "%s); } ", arglist.buf ? arglist.buf : "");
    }
    if (is_sprint) {
        fprintf(g_em->out, "char *__res%d = (__fpb%d != __fb%d) ? ro_str_box_take(__fpb%d) : ro_str_box(__fb%d); ",
                id, id, id, id, id);
    } else if (!direct_print) {
        fprintf(g_em->out, "fwrite(__fpb%d, 1, (size_t)__n%d, %s); ", id, id, out);
    }
    for (int i2 = 1; i2 < e->argc; i2++) {
        char *at = em_infer_type(e->args[i2]);
        if (at && em_is_owned_type(at) && em_produces_owned(e->args[i2])) {
            char tb[64];
            snprintf(tb, sizeof tb, "__fx%d_%d", id, i2);
            char *rel = em_release_call(at, tb);
            if (rel) { fprintf(g_em->out, "%s; ", rel); free(rel); }
        }
        free(at);
    }
    if (is_sprint) {
        fprintf(g_em->out, "__res%d; })", id);
    } else if (e->fatal) {
        const ErrKind *ek = find_error_kind(e->err_kind ? e->err_kind : "unknown");
        fprintf(g_em->out, "fflush(%s); exit(%d); })", out, ek ? ek->code : 1);
    } else if (!direct_print) {
        fprintf(g_em->out, "if (__fpb%d != __fb%d) free(__fpb%d); 0; })", id, id, id);
    } else {
        fprintf(g_em->out, "0; })");
    }
    free(cfmt.buf);
    free(arglist.buf);
    free(fa);
    for (int i2 = 0; i2 < nseg; i2++) free(segs[i2]);
    free(segs);
    free(seglens);
    return 1;
}

/* ---- data_file_system expression emission (SPEC 10.34) ----------
 * Filter/column expressions reference table columns by name. The
 * emitter declares a numeric and a text local per referenced name
 * inside a generated row loop (column shadows user variable; a
 * missing column falls back to the user variable of that name, or
 * dies at runtime). Numeric operations are floating-point (NumPy
 * style), matching the interpreter's f64 column binding. */
typedef struct { char *name; char *utype; } DataVarInfo;
static DataVarInfo *g_data_vars;
static int g_data_var_count, g_data_var_cap, g_data_id;
static void data_vars_reset(void) { g_data_var_count = 0; }
static void data_vars_add(const char *name) {
    for (int i = 0; i < g_data_var_count; i++)
        if (strcmp(g_data_vars[i].name, name) == 0) return;
    if (g_data_var_count >= g_data_var_cap) {
        g_data_var_cap = g_data_var_cap ? g_data_var_cap * 2 : 16;
        g_data_vars = xrealloc(g_data_vars, (size_t)g_data_var_cap * sizeof(DataVarInfo));
    }
    g_data_vars[g_data_var_count].name = (char *)name;
    g_data_vars[g_data_var_count].utype = (char *)em_var_type(name);
    g_data_var_count++;
}
static DataVarInfo *data_var_find(const char *name) {
    for (int i = 0; i < g_data_var_count; i++)
        if (strcmp(g_data_vars[i].name, name) == 0) return &g_data_vars[i];
    return NULL;
}
static void data_collect_vars(Expr *e) {
    if (!e) return;
    if (e->kind == EX_VAR) data_vars_add(e->name);
    data_collect_vars(e->left);
    data_collect_vars(e->right);
    data_collect_vars(e->left2);
    for (int i = 0; i < e->argc; i++) data_collect_vars(e->args[i]);
}
static int data_is_string_expr(Expr *e) {
    if (!e) return 0;
    switch (e->kind) {
        case EX_STRING: case EX_COLORMOD: return 1;
        case EX_VAR: {
            DataVarInfo *v = data_var_find(e->name);
            return v && v->utype && (strcmp(v->utype, "string") == 0 || strcmp(v->utype, "code") == 0);
        }
        case EX_BINARY:
            return e->op == T_PLUS && (data_is_string_expr(e->left) || data_is_string_expr(e->right));
        case EX_CALL:
            return e->name && strcmp(e->name, "sprint") == 0;
        case EX_TRY: return data_is_string_expr(e->left);
        default: return 0;
    }
}
static void em_data_die_expr(void) {
    fputs("({ ro_data_die(\"state\", \"expression is not supported in compiled data_file_system code "
          "(use column names, numbers, text, comparisons and min/max/abs/sqrt/pow/floor/ceil/len)\"); 0; })", g_em->out);
}
static void em_data_expr(Expr *e, int want_str) {
    if (!e) { fputs("0", g_em->out); return; }
    switch (e->kind) {
        case EX_INT: fprintf(g_em->out, "%lldLL", (long long)e->int_val); return;
        case EX_FLOAT: {
            if (isnan(e->float_val)) { fputs("(0.0/0.0)", g_em->out); return; }
            if (isinf(e->float_val)) { fputs(e->float_val > 0 ? "(1e9999)" : "(-1e9999)", g_em->out); return; }
            char fb[64];
            snprintf(fb, sizeof fb, "%.17g", e->float_val);
            fputs(fb, g_em->out);
            if (!strchr(fb, '.') && !strchr(fb, 'e') && !strchr(fb, 'E')) fputs(".0", g_em->out);
            return;
        }
        case EX_STRING:
            fputs("ro_str_box_intern(", g_em->out);
            em_c_string(e->str_val ? e->str_val : "");
            fputs(")", g_em->out);
            return;
        case EX_BOOL: fputs(e->bool_val ? "1" : "0", g_em->out); return;
        case EX_CHAR: fprintf(g_em->out, "%lldLL", (long long)e->int_val); return;
        case EX_VAR: {
            if (want_str) fprintf(g_em->out, "__ds%d_%s", g_data_id, e->name);
            else fprintf(g_em->out, "__dn%d_%s", g_data_id, e->name);
            return;
        }
        case EX_UNARY:
            if (e->op == T_MINUS) {
                fputs("(-(", g_em->out);
                em_data_expr(e->left, 0);
                fputs("))", g_em->out);
                return;
            }
            if (e->op == T_BANG) {
                fputs("(!(", g_em->out);
                em_data_expr(e->left, 0);
                fputs("))", g_em->out);
                return;
            }
            em_data_die_expr();
            return;
        case EX_BINARY: {
            TokType op = e->op;
            if (op == T_ANDAND || op == T_OROR) {
                fprintf(g_em->out, "((");
                em_data_expr(e->left, 0);
                fprintf(g_em->out, ") %s (", op == T_ANDAND ? "&&" : "||");
                em_data_expr(e->right, 0);
                fputs("))", g_em->out);
                return;
            }
            int is_str = data_is_string_expr(e->left) || data_is_string_expr(e->right);
            if (op == T_EQEQ || op == T_NEQ || op == T_LT || op == T_LE || op == T_GT || op == T_GE) {
                if (is_str) {
                    const char *cmp = op == T_EQEQ ? "== 0" : op == T_NEQ ? "!= 0" :
                                      op == T_LT ? "< 0" : op == T_LE ? "<= 0" :
                                      op == T_GT ? "> 0" : ">= 0";
                    fprintf(g_em->out, "(strcmp(");
                    em_data_expr(e->left, 1);
                    fputs(", ", g_em->out);
                    em_data_expr(e->right, 1);
                    fprintf(g_em->out, ") %s)", cmp);
                    return;
                }
                const char *sym = op == T_EQEQ ? "==" : op == T_NEQ ? "!=" :
                                  op == T_LT ? "<" : op == T_LE ? "<=" :
                                  op == T_GT ? ">" : ">=";
                fputs("((", g_em->out);
                em_data_expr(e->left, 0);
                fprintf(g_em->out, ") %s (", sym);
                em_data_expr(e->right, 0);
                fputs("))", g_em->out);
                return;
            }
            if (op == T_PLUS && is_str) {
                fputs("ro_data_concat(", g_em->out);
                em_data_expr(e->left, 1);
                fputs(", ", g_em->out);
                em_data_expr(e->right, 1);
                fputs(")", g_em->out);
                return;
            }
            if (op == T_PERCENT) {
                fputs("fmod(", g_em->out);
                em_data_expr(e->left, 0);
                fputs(", ", g_em->out);
                em_data_expr(e->right, 0);
                fputs(")", g_em->out);
                return;
            }
            if (op == T_PLUS || op == T_MINUS || op == T_STAR || op == T_SLASH) {
                const char *sym = op == T_PLUS ? "+" : op == T_MINUS ? "-" :
                                  op == T_STAR ? "*" : "/";
                fputs("((", g_em->out);
                em_data_expr(e->left, 0);
                fprintf(g_em->out, ") %s (", sym);
                em_data_expr(e->right, 0);
                fputs("))", g_em->out);
                return;
            }
            em_data_die_expr();
            return;
        }
        case EX_CALL: {
            const char *nm = e->name ? e->name : "";
            if (strcmp(nm, "min") == 0 && e->argc == 2) {
                fputs("fmin(", g_em->out);
                em_data_expr(e->args[0], 0); fputs(", ", g_em->out);
                em_data_expr(e->args[1], 0); fputs(")", g_em->out);
                return;
            }
            if (strcmp(nm, "max") == 0 && e->argc == 2) {
                fputs("fmax(", g_em->out);
                em_data_expr(e->args[0], 0); fputs(", ", g_em->out);
                em_data_expr(e->args[1], 0); fputs(")", g_em->out);
                return;
            }
            if (strcmp(nm, "abs") == 0 && e->argc == 1) {
                fputs("fabs(", g_em->out); em_data_expr(e->args[0], 0); fputs(")", g_em->out); return;
            }
            if (strcmp(nm, "sqrt") == 0 && e->argc == 1) {
                fputs("sqrt(", g_em->out); em_data_expr(e->args[0], 0); fputs(")", g_em->out); return;
            }
            if (strcmp(nm, "pow") == 0 && e->argc == 2) {
                fputs("pow(", g_em->out);
                em_data_expr(e->args[0], 0); fputs(", ", g_em->out);
                em_data_expr(e->args[1], 0); fputs(")", g_em->out);
                return;
            }
            if (strcmp(nm, "floor") == 0 && e->argc == 1) {
                fputs("floor(", g_em->out); em_data_expr(e->args[0], 0); fputs(")", g_em->out); return;
            }
            if (strcmp(nm, "ceil") == 0 && e->argc == 1) {
                fputs("ceil(", g_em->out); em_data_expr(e->args[0], 0); fputs(")", g_em->out); return;
            }
            if (strcmp(nm, "len") == 0 && e->argc == 1) {
                fputs("ro_data_str_len(", g_em->out);
                em_data_expr(e->args[0], 1);
                fputs(")", g_em->out);
                return;
            }
            em_data_die_expr();
            return;
        }
        case EX_METHOD: {
            const char *nm = e->name ? e->name : "";
            int is_len = strcmp(nm, "len") == 0 && e->argc == 0;
            int is_contains = strcmp(nm, "contains") == 0 && e->argc == 1;
            int is_starts = strcmp(nm, "starts_with") == 0 && e->argc == 1;
            int is_ends = strcmp(nm, "ends_with") == 0 && e->argc == 1;
            if (is_len) {
                fputs("ro_data_str_len(", g_em->out);
                em_data_expr(e->left, 1);
                fputs(")", g_em->out);
                return;
            }
            if (is_contains || is_starts || is_ends) {
                fprintf(g_em->out, "%s(", is_contains ? "ro_data_str_contains" :
                        is_starts ? "ro_data_str_starts" : "ro_data_str_ends");
                em_data_expr(e->left, 1);
                fputs(", ", g_em->out);
                em_data_expr(e->args[0], 1);
                fputs(")", g_em->out);
                return;
            }
            em_data_die_expr();
            return;
        }
        case EX_FIELD:
            if (e->name && strcmp(e->name, "len") == 0 && data_is_string_expr(e->left)) {
                fputs("ro_data_str_len(", g_em->out);
                em_data_expr(e->left, 1);
                fputs(")", g_em->out);
                return;
            }
            em_data_die_expr();
            return;
        case EX_TRY: em_data_expr(e->left, want_str); return;
        default:
            em_data_die_expr();
            return;
    }
}

static void em_data_loop(Stmt *s, int is_column) {
    int id = em_tmp();
    g_data_id = id;
    data_vars_reset();
    data_collect_vars(s->expr);
    const char *tbl = s->data_table;
    em_ind(g_em->indent);
    fprintf(g_em->out, "{ if (!v_%s || v_%s->kind != 0) ro_data_die(\"type\", \"'%s' is not a data table (it is a fitted model)\");\n",
            tbl, tbl, tbl);
    em_ind(g_em->indent + 1);
    fprintf(g_em->out, "RoDataTable *__dtsrc%d = v_%s->tab;\n", id, tbl);
    if (!is_column) {
        em_ind(g_em->indent + 1);
        fprintf(g_em->out, "RoDataTable *__dtout%d = ro_data_header_clone(__dtsrc%d);\n", id, id);
    } else {
        em_ind(g_em->indent + 1);
        fprintf(g_em->out, "int64_t __dtcol%d = ro_data_find_col(__dtsrc%d, ", id, id);
        em_c_string(s->data_col);
        fputs(");\n", g_em->out);
        if (s->data_op == DATA_MAKE_COLUMN) {
            em_ind(g_em->indent + 1);
            fprintf(g_em->out, "if (__dtcol%d < 0) { ro_data_add_col(__dtsrc%d, ", id, id);
            em_c_string(s->data_col);
            fprintf(g_em->out, "); __dtcol%d = __dtsrc%d->ncols - 1; }\n", id, id);
        } else {
            em_ind(g_em->indent + 1);
            fprintf(g_em->out, "if (__dtcol%d < 0) (void)ro_data_col_or_die(__dtsrc%d, ", id, id);
            em_c_string(s->data_col);
            fputs(");\n", g_em->out);
        }
    }
    em_ind(g_em->indent + 1);
    fprintf(g_em->out, "for (int64_t __dtr%d = 0; __dtr%d < __dtsrc%d->nrows; __dtr%d++) {\n", id, id, id, id);
    for (int i = 0; i < g_data_var_count; i++) {
        DataVarInfo *v = &g_data_vars[i];
        const char *nm = v->name;
        int user_num = v->utype && (ct_is_int_type(v->utype) || strcmp(v->utype, "f64") == 0 ||
                                    strcmp(v->utype, "f32") == 0 || strcmp(v->utype, "char") == 0);
        int user_str = v->utype && (strcmp(v->utype, "string") == 0 || strcmp(v->utype, "code") == 0);
        em_ind(g_em->indent + 2);
        fprintf(g_em->out, "_Bool __has%d_%s = ro_data_has_col(__dtsrc%d, \"%s\");\n", id, nm, id, nm);
        em_ind(g_em->indent + 2);
        fprintf(g_em->out, "double __dn%d_%s = __has%d_%s ? ro_data_row_num(__dtsrc%d, (int)__dtr%d, \"%s\") : ",
                id, nm, id, nm, id, id, nm);
        if (user_num) fprintf(g_em->out, "(double)(v_%s);\n", nm);
        else fputs("0.0;\n", g_em->out);
        em_ind(g_em->indent + 2);
        fprintf(g_em->out, "char *__ds%d_%s = __has%d_%s ? ro_data_row_text(__dtsrc%d, (int)__dtr%d, \"%s\") : ",
                id, nm, id, nm, id, id, nm);
        if (user_str) fprintf(g_em->out, "v_%s;\n", nm);
        else fputs("\"\";\n", g_em->out);
        if (!v->utype) {
            em_ind(g_em->indent + 2);
            fprintf(g_em->out, "if (!__has%d_%s) ro_data_die(\"range\", \"no column or variable named \\\"%s\\\" in data expression\");\n",
                    id, nm, nm);
        }
    }
    em_ind(g_em->indent + 2);
    if (!is_column) {
        if (data_is_string_expr(s->expr)) {
            fputs("if ((", g_em->out);
            em_data_expr(s->expr, 1);
            fputs(")[0] != 0) ", g_em->out);
        } else {
            fputs("if (", g_em->out);
            em_data_expr(s->expr, 0);
            fputs(") ", g_em->out);
        }
        fprintf(g_em->out, "ro_data_append_row_copy(__dtout%d, __dtsrc%d, (int)__dtr%d);\n", id, id, id);
    } else {
        fprintf(g_em->out, "ro_data_set_cell(__dtsrc%d, (int)__dtr%d, (int)__dtcol%d, ", id, id, id);
        if (data_is_string_expr(s->expr)) {
            fputs("xstrdup2(", g_em->out);
            em_data_expr(s->expr, 1);
            fputs(")", g_em->out);
        } else if (s->expr->kind == EX_BINARY &&
                   (s->expr->op == T_EQEQ || s->expr->op == T_NEQ || s->expr->op == T_LT ||
                    s->expr->op == T_LE || s->expr->op == T_GT || s->expr->op == T_GE ||
                    s->expr->op == T_ANDAND || s->expr->op == T_OROR) ||
                   (s->expr->kind == EX_UNARY && s->expr->op == T_BANG) ||
                   s->expr->kind == EX_BOOL) {
            fputs("ro_data_text_bool(", g_em->out);
            em_data_expr(s->expr, 0);
            fputs(")", g_em->out);
        } else {
            fputs("ro_data_text_f64(", g_em->out);
            em_data_expr(s->expr, 0);
            fputs(")", g_em->out);
        }
        fputs(");\n", g_em->out);
    }
    em_ind(g_em->indent + 1);
    fputs("}\n", g_em->out);
    if (!is_column) {
        em_ind(g_em->indent + 1);
        fprintf(g_em->out, "v_%s = ro_data_box_new(__dtout%d);\n", s->name, id);
    }
    em_ind(g_em->indent);
    fputs("}\n", g_em->out);
}

static void em_data_str_array(char **strs, int n) {
    fputs("(char *[]){", g_em->out);
    for (int i = 0; i < n; i++) {
        if (i) fputs(", ", g_em->out);
        em_c_string(strs[i]);
    }
    fputs("}", g_em->out);
}
static void em_data_check_table(Stmt *s) {
    em_ind(g_em->indent);
    fprintf(g_em->out, "if (!v_%s || v_%s->kind != 0) ro_data_die(\"type\", \"'%s' is not a data table (it is a fitted model)\");\n",
            s->data_table, s->data_table, s->data_table);
}
static void em_data_declare_table(Stmt *s) {
    char vb[512];
    snprintf(vb, sizeof vb, "v_%s", s->name);
    em_var_declare_mut(s->name, "table", 1);
    em_owned_add_force(vb, "table", 1);
}
static void em_data_text_cell(Expr *e) {
    char *t = em_infer_type(e);
    if (t && (strcmp(t, "string") == 0 || strcmp(t, "code") == 0)) {
        fputs("ro_data_text_str(", g_em->out);
        em_expr(e, "string");
        fputs(")", g_em->out);
    } else if (t && strcmp(t, "bool") == 0) {
        fputs("ro_data_text_bool(", g_em->out);
        em_expr(e, "bool");
        fputs(")", g_em->out);
    } else if (t && (strcmp(t, "f64") == 0 || strcmp(t, "f32") == 0)) {
        fputs("ro_data_text_f64(", g_em->out);
        em_expr(e, "f64");
        fputs(")", g_em->out);
    } else if (t && (ct_is_int_type(t) || strcmp(t, "char") == 0)) {
        fputs("ro_data_text_i64(", g_em->out);
        em_expr(e, "i64");
        fputs(")", g_em->out);
    } else {
        fputs("({ ro_data_fail(\"type\", \"cannot store a %s value in a data table (use text or numbers)\", \"", g_em->out);
        fputs(t ? t : "unknown", g_em->out);
        fputs("\"); (char *)0; })", g_em->out);
    }
    free(t);
}

static void em_stmt_inline(Stmt *s) {
    if (s->kind == ST_LET) {
        const char *saved_let_name = g_em->let_name;
        int saved_let_patch = g_em->let_self_patch;
        g_em->let_name = s->name;
        g_em->let_self_patch = 0;
        if (s->expr && s->expr->kind == EX_CLOSURE) {
            FuncDef *lf0 = find_function(s->expr->name);
            if (lf0 && stmt_references_var(lf0->body, s->name, 0))
                g_em->let_self_patch = 1;
        }
        const char *decl = s->decl_type;
        char *inferred = NULL;
        if (!decl) { inferred = em_infer_type(s->expr); decl = inferred; }
        /* Generic closure variable: GenCl box instead of a concrete
         * closure struct (decl type still records the generic fn). */
        const char *gen_origin = NULL;
        char *decl_ctype = NULL;
        if (s->expr && s->expr->kind == EX_CLOSURE) {
            FuncDef *glf = find_function(s->expr->name);
            if (glf && glf->type_param_count > 0) gen_origin = glf->name;
        } else if (s->expr && s->expr->kind == EX_VAR) {
            gen_origin = em_var_gen_origin(s->expr->name);
        }
        if (gen_origin) {
            em_emit_gencl_struct(gen_origin);
            decl_ctype = xmalloc(strlen(gen_origin) + 24);
            sprintf(decl_ctype, "struct GenCl_%s *", gen_origin);
        } else {
            em_emit_struct_for(decl);
        }
        const char *dct = decl_ctype ? decl_ctype : em_ctype(decl);
        /* Top-scope shadow of a param/capture (same type): assignment,
         * not redeclaration. Ref-typed shadows release the old value
         * (the slot's single owned entry covers the final release). */
        int top_shadow = 0;
        if (g_em->in_function_top && g_em->var_mark_depth == g_em->fn_base_depth &&
            !em_hoisted_has(g_em_hoisted, g_em_hoisted_count, s->name)) {
            for (int vi = g_em->var_count - 1; vi >= g_globals_saved_count; vi--)
                if (strcmp(g_em->vars[vi].name, s->name) == 0 &&
                    strcmp(g_em->vars[vi].type, decl) == 0) top_shadow = 1;
        }
        if (top_shadow && em_is_owned_type(decl)) {
            int id = em_tmp();
            char oldbuf[1024];
            snprintf(oldbuf, sizeof oldbuf, "__old%d", id);
            fprintf(g_em->out, "({ %s __old%d = v_%s; %s __nv%d = ",
                    dct, id, s->name, dct, id);
            em_expr(s->expr, decl);
            fprintf(g_em->out, "; v_%s = __nv%d; ", s->name, id);
            if ((s->expr->kind == EX_VAR || s->expr->kind == EX_FIELD ||
                s->expr->kind == EX_INDEX || s->expr->kind == EX_TRY || s->expr->kind == EX_METHOD) && !em_produces_owned(s->expr)) {
                char eb[64];
                snprintf(eb, sizeof eb, "__nv%d", id);
                char *rc = em_retain_call(decl, eb);
                if (rc) { fprintf(g_em->out, "%s; ", rc); free(rc); }
            }
            {
                char *rel;
                if (gen_origin) {
                    rel = xmalloc(strlen(gen_origin) + strlen(oldbuf) + 32);
                    sprintf(rel, "ro_release_GenCl_%s(%s)", gen_origin, oldbuf);
                } else rel = em_release_call(decl, oldbuf);
                if (rel) { fprintf(g_em->out, "%s; ", rel); free(rel); }
            }
            fprintf(g_em->out, "(void)__old%d; })", id);
            em_var_declare_mut(s->name, decl, s->is_mutable);
            if (gen_origin) em_var_set_gen_origin(s->name, gen_origin);
            if (inferred) free(inferred);
            g_em->let_name = saved_let_name;
            g_em->let_self_patch = saved_let_patch;
            return;
        }
        /* Recursive lambda (B9 finish): declare the name before the
         * initializer so the closure captures itself; the comma
         * sequence NULLs/stores it before the creation reads it. */
        int self_rec = (s->expr && s->expr->kind == EX_CLOSURE);
        FuncDef *lf_rec = self_rec ? find_function(s->expr->name) : NULL;
        int self_patch = self_rec && lf_rec &&
                         stmt_references_var(lf_rec->body, s->name, 0);
        if (self_rec) em_var_declare_mut(s->name, decl, s->is_mutable);
        if (gen_origin) em_var_set_gen_origin(s->name, gen_origin);
        if (top_shadow ||
            (em_hoisted_has(g_em_hoisted, g_em_hoisted_count, s->name) &&
             (!em_hoisted_has(g_em_hoisted_done, g_em_hoisted_done_count, s->name) ||
              (g_em->in_function_top && g_em->var_mark_depth == g_em->fn_base_depth)))) {
            /* hoisted var: first let assigns the predeclared slot;
             * later lets at the same (function-top) depth also assign
             * (map_string redefinition ritual) instead of redeclaring */
            if (!em_hoisted_has(g_em_hoisted_done, g_em_hoisted_done_count, s->name)) {
                if (g_em_hoisted_done_count >= g_em_hoisted_done_cap) {
                    g_em_hoisted_done_cap = g_em_hoisted_done_cap ? g_em_hoisted_done_cap * 2 : 16;
                    g_em_hoisted_done = xrealloc(g_em_hoisted_done, (size_t)g_em_hoisted_done_cap * sizeof(char *));
                }
                g_em_hoisted_done[g_em_hoisted_done_count++] = s->name;
            }
            if (self_patch) fprintf(g_em->out, "v_%s = (v_%s = ", s->name, s->name);
            else fprintf(g_em->out, "v_%s = ", s->name);
        } else if (self_patch) {
            fprintf(g_em->out, "%s v_%s = (v_%s = NULL, v_%s = ",
                    dct, s->name, s->name, s->name);
        } else {
            fprintf(g_em->out, "%s v_%s = ", dct, s->name);
        }
        {
            /* Upcast (subclass -> ancestor/interface) needs a cast. */
            const char *save_hint = g_em_expected;
            g_em_expected = decl;
            char *it_ = em_infer_type(s->expr);
            ClassDef *icd_ = find_class(it_);
            int need_cast = icd_ && strcmp(it_, decl) != 0 &&
                            ((find_class(decl) && class_is_subtype(icd_, decl)) ||
                             find_iface(decl));
            if (need_cast) fprintf(g_em->out, "(%s)(", dct);
            em_expr(s->expr, decl);
            if (need_cast) fputc(')', g_em->out);
            free(it_);
            g_em_expected = save_hint;
        }
        if (self_patch) {
            /* Patch the self-capture now that v_<name> holds the closure
             * (only when referenced: an unconditional self-capture is a
             * closure<->env refcount cycle leaking every let-lambda). */
            fprintf(g_em->out,
                    ", ((v_%s) ? ((v_%s)->refcount++, ((struct Env_%s *)v_%s->env)->f_%s = v_%s, 0) : 0), v_%s)",
                    s->name, s->name, lf_rec->name, s->name, s->name, s->name, s->name);
        }
        em_var_declare_mut(s->name, decl, s->is_mutable);
        if (gen_origin) em_var_set_gen_origin(s->name, gen_origin);
        /* Ownership: register ref-typed locals for cleanup release.
         * Retain only when the initializer aliases an existing holder
         * (variable/field/element); fresh values arrive owned.
         * (Top shadows reuse the slot's existing owned entry.) */
        if (!top_shadow && em_is_owned_type(decl)) {
            char cname[512];
            snprintf(cname, sizeof cname, "v_%s", s->name);
            if (gen_origin) em_owned_add_gen(cname, decl, gen_origin);
            else em_owned_add(cname, decl);
            if ((s->expr->kind == EX_VAR || s->expr->kind == EX_FIELD ||
                s->expr->kind == EX_INDEX || s->expr->kind == EX_TRY || s->expr->kind == EX_METHOD) && !em_produces_owned(s->expr)) {
                char *rc = em_retain_call(decl, cname);
                if (rc) { fprintf(g_em->out, "; %s", rc); free(rc); }
            }
        }
        if (inferred) free(inferred);
        g_em->let_name = saved_let_name;
        g_em->let_self_patch = saved_let_patch;
        return;
    }
    if (s->kind == ST_EXPR) { em_expr(s->expr, NULL); return; }
    if (s->kind == ST_INCDEC) {
        if (!s->target) {
            fprintf(g_em->out, "v_%s%s", s->name, s->delta > 0 ? "++" : "--");
        } else if (s->target->kind == EX_INDEX) {
            /* handled as a full statement expression (still inline-safe) */
            em_stmt(s);
        } else {
            char *bt = em_infer_type(s->target->left);
            fputc('(', g_em->out);
            em_expr(s->target->left, bt);
            fprintf(g_em->out, ")->f_%s%s", s->target->name, s->delta > 0 ? "++" : "--");
        }
        return;
    }
    if (s->kind == ST_ASSIGN) {
        if (!s->target) {
            fprintf(g_em->out, "v_%s %s ", s->name, em_compound_suffix(s->op));
            {
                const char *save_hint = g_em_expected;
                g_em_expected = em_var_type(s->name);
                em_expr(s->expr, em_var_type(s->name));
                g_em_expected = save_hint;
            }
        } else if (s->target->kind == EX_INDEX) {
            em_stmt(s);
        } else {
            char *bt = em_infer_type(s->target->left);
            fputc('(', g_em->out);
            em_expr(s->target->left, bt);
            fprintf(g_em->out, ")->f_%s %s ", s->target->name, em_compound_suffix(s->op));
            em_expr(s->expr, NULL);
        }
        return;
    }
    em_stmt(s);
}

/* Emit an expression yielding a finished job's typed result. */
static void em_emit_conc_result_expr(const char *jobcexpr, const char *jobret,
                                     int kind, Expr *timeout_expr, int timeout_factor) {
    int id = em_tmp();
    if (kind == CONC_K_PROCESS) {
        fprintf(g_em->out, "({ RoJson *__pj%d = %s((RoJob *)(%s)",
                id, timeout_expr ? "ro_job_process_json_timeout" : "ro_job_process_json",
                jobcexpr);
        if (timeout_expr) {
            fputs(", (int64_t)(", g_em->out);
            em_expr(timeout_expr, "i64");
            fprintf(g_em->out, ") * %d", timeout_factor);
        }
        fputs("); ", g_em->out);
        fprintf(g_em->out, "%s __pv%d = ", em_ctype(jobret), id);
        {
            char jb[64];
            snprintf(jb, sizeof jb, "__pj%d", id);
            em_emit_json_to_typed(jb, jobret);
        }
        fprintf(g_em->out, "; ro_json_release(__pj%d); __pv%d; })", id, id);
        return;
    }
    fprintf(g_em->out, "({ RoVal __qv%d = %s((RoJob *)(%s)",
            id, timeout_expr ? "ro_job_result_timeout" : "ro_job_result", jobcexpr);
    if (timeout_expr) {
        fputs(", (int64_t)(", g_em->out);
        em_expr(timeout_expr, "i64");
        fprintf(g_em->out, ") * %d", timeout_factor);
    }
    fputs("); ", g_em->out);
    {
        char qb[64];
        snprintf(qb, sizeof qb, "__qv%d", id);
        em_emit_roval_to_typed(qb, jobret);
    }
    fprintf(g_em->out, "; })", id);
}

static void em_stmt(Stmt *s) {
    switch (s->kind) {
        case ST_EMPTY: return;
        case ST_CATCH_BEGIN:
            if (g_em->prog && g_em->prog->imported_catch_error)
                fputs("ro_catch_begin();\n", g_em->out);
            return;
        case ST_CATCH_END:
            if (g_em->prog && g_em->prog->imported_catch_error)
                fputs("ro_catch_end();\n", g_em->out);
            return;
        case ST_BLOCK: em_block(s); return;
        case ST_CLI: {
            int cid = em_tmp();
            char pfx[64];
            snprintf(pfx, sizeof pfx, "ro_clis%d_", cid);
            {
                FILE *prev = em_switch(g_em->f_types);
                fprintf(g_em->out, "static const char %sapp[] = ", pfx);
                em_c_string(s->cli_app ? s->cli_app : "");
                fputs(";\n", g_em->out);
                fprintf(g_em->out, "static const char %sabout[] = ", pfx);
                em_c_string(s->cli_about ? s->cli_about : "");
                fputs(";\n", g_em->out);
                fputs("static const char *", g_em->out);
                fprintf(g_em->out, "%scmds[] = {", pfx);
                for (int i = 0; i < s->cli_cmd_count; i++) {
                    if (i) fputs(", ", g_em->out);
                    em_c_string(s->cli_cmds[i].name);
                }
                if (s->cli_cmd_count == 0) fputs("NULL", g_em->out);
                fputs("};\n", g_em->out);
                fputs("static const char *", g_em->out);
                fprintf(g_em->out, "%sabouts[] = {", pfx);
                for (int i = 0; i < s->cli_cmd_count; i++) {
                    if (i) fputs(", ", g_em->out);
                    em_c_string(s->cli_cmds[i].about ? s->cli_cmds[i].about : "");
                }
                if (s->cli_cmd_count == 0) fputs("NULL", g_em->out);
                fputs("};\n", g_em->out);
                fputs("static const char *", g_em->out);
                fprintf(g_em->out, "%spnames[] = {", pfx);
                int firstp = 1;
                for (int i = 0; i < s->cli_cmd_count; i++)
                    for (int pj = 0; pj < s->cli_cmds[i].param_count; pj++) {
                        if (!firstp) fputs(", ", g_em->out);
                        firstp = 0;
                        em_c_string(s->cli_cmds[i].params[pj].name);
                    }
                if (firstp) fputs("NULL", g_em->out);
                fputs("};\n", g_em->out);
                fputs("static const char *", g_em->out);
                fprintf(g_em->out, "%spabouts[] = {", pfx);
                firstp = 1;
                for (int i = 0; i < s->cli_cmd_count; i++)
                    for (int pj = 0; pj < s->cli_cmds[i].param_count; pj++) {
                        if (!firstp) fputs(", ", g_em->out);
                        firstp = 0;
                        em_c_string(s->cli_cmds[i].params[pj].about ? s->cli_cmds[i].params[pj].about : "");
                    }
                if (firstp) fputs("NULL", g_em->out);
                fputs("};\n", g_em->out);
                fputs("static const char *", g_em->out);
                fprintf(g_em->out, "%spdefaults[] = {", pfx);
                firstp = 1;
                for (int i = 0; i < s->cli_cmd_count; i++)
                    for (int pj = 0; pj < s->cli_cmds[i].param_count; pj++) {
                        if (!firstp) fputs(", ", g_em->out);
                        firstp = 0;
                        if (s->cli_cmds[i].params[pj].deflt) em_c_string(s->cli_cmds[i].params[pj].deflt);
                        else fputs("NULL", g_em->out);
                    }
                if (firstp) fputs("NULL", g_em->out);
                fputs("};\n", g_em->out);
                fputs("static const int64_t ", g_em->out);
                fprintf(g_em->out, "%spkinds[] = {", pfx);
                firstp = 1;
                for (int i = 0; i < s->cli_cmd_count; i++)
                    for (int pj = 0; pj < s->cli_cmds[i].param_count; pj++) {
                        if (!firstp) fputs(", ", g_em->out);
                        firstp = 0;
                        fprintf(g_em->out, "%d", s->cli_cmds[i].params[pj].kind == 'f' ? 0 :
                                s->cli_cmds[i].params[pj].kind == 'o' ? 1 : 2);
                    }
                if (firstp) fputs("0", g_em->out);
                fputs("};\n", g_em->out);
                fputs("static const int64_t ", g_em->out);
                fprintf(g_em->out, "%spoffs[] = {", pfx);
                {
                    int off = 0;
                    for (int i = 0; i < s->cli_cmd_count; i++) {
                        if (i) fputs(", ", g_em->out);
                        fprintf(g_em->out, "%d", off);
                        off += s->cli_cmds[i].param_count;
                    }
                    if (s->cli_cmd_count == 0) fputs("0", g_em->out);
                }
                fputs("};\n", g_em->out);
                fputs("static const int64_t ", g_em->out);
                fprintf(g_em->out, "%spcnts[] = {", pfx);
                for (int i = 0; i < s->cli_cmd_count; i++) {
                    if (i) fputs(", ", g_em->out);
                    fprintf(g_em->out, "%d", s->cli_cmds[i].param_count);
                }
                if (s->cli_cmd_count == 0) fputs("0", g_em->out);
                fputs("};\n", g_em->out);
                g_em->out = prev;
            }
            em_ind(g_em->indent);
            fprintf(g_em->out, "char **%svals = NULL; int64_t *%sflags = NULL;\n", pfx, pfx);
            em_ind(g_em->indent);
            fprintf(g_em->out, "int64_t %scmd = ro_cli_parse(ro_argc, ro_argv, %sapp, %scmds, %sabouts, %d, %spnames, %spabouts, %spdefaults, %spkinds, %spoffs, %spcnts, &%svals, &%sflags);\n",
                    pfx, pfx, pfx, pfx, s->cli_cmd_count, pfx, pfx, pfx, pfx, pfx, pfx, pfx, pfx);
            em_ind(g_em->indent);
            fprintf(g_em->out, "switch (%scmd) {\n", pfx);
            {
                /* vals/flags are per-command arrays (length = this
                 * command's param count), so params index by pi alone,
                 * not by their offset in the flattened spec tables. */
                for (int ci = 0; ci < s->cli_cmd_count; ci++) {
                    CliCmd *cmd = &s->cli_cmds[ci];
                    fprintf(g_em->out, "    case %d: {\n", ci);
                    em_var_push_scope();
                    for (int pi = 0; pi < cmd->param_count; pi++) {
                        CliParam *pr = &cmd->params[pi];
                        const char *pt = pr->kind == 'f' ? "bool" : "string";
                        em_var_declare_mut(pr->name, pt, 0);
                        fprintf(g_em->out, "        %s v_%s = %s%s[%d];\n",
                                em_ctype(pt), pr->name,
                                pr->kind == 'f' ? pfx : pfx,
                                pr->kind == 'f' ? "flags" : "vals", pi);
                    }
                    em_stmt(cmd->body);
                    em_var_pop_scope();
                    fprintf(g_em->out, "    break; }\n");
                }
            }
            em_ind(g_em->indent);
            fputs("}\n", g_em->out);
            /* Release the parsed values (boxed strings: a body that
             * retained one keeps it alive via its refcount). */
            em_ind(g_em->indent);
            fprintf(g_em->out, "{ int64_t __cn%d = %spcnts[%scmd]; for (int64_t __ci%d = 0; __ci%d < __cn%d; __ci%d++) ro_release_str(%svals[__ci%d]); free(%svals); free(%sflags); }\n",
                    cid, pfx, pfx, cid, cid, cid, cid, pfx, cid, pfx, pfx);
            return;
        }
        case ST_SETUP: {
            for (int i = 0; i < s->body->count; i++) em_stmt(s->body->stmts[i]);
            return;
        }
        case ST_LOOPDEV: {
            em_ind(g_em->indent);
            fputs("while (1) {\n", g_em->out);
            g_em->indent++;
            for (int i = 0; i < s->body->count; i++) em_stmt(s->body->stmts[i]);
            g_em->indent--;
            em_ind(g_em->indent);
            fputs("}\n", g_em->out);
            return;
        }
        case ST_ESP32: {
            int eid = em_tmp();
            char hname[64];
            snprintf(hname, sizeof hname, "ro_esp%d", eid);
            em_ind(g_em->indent);
            fprintf(g_em->out, "{ struct RoEsp %s = {0};\n", hname);
            g_em->indent++;
            em_ind(g_em->indent);
            fprintf(g_em->out, "%s.device = %d;\n", hname, s->dev_kind);
            em_ind(g_em->indent);
            fprintf(g_em->out, "ro_esp_top%d: ro_esp_reset(&%s);\n", eid, hname);
            if (g_em->esp_depth < 16) {
                g_em->esp_handles[g_em->esp_depth] = xstrdup(hname);
                g_em->esp_ids[g_em->esp_depth] = eid;
                g_em->esp_depth++;
            }
            if (s->dev_kind >= 4) {
                char fname[64];
                snprintf(fname, sizeof fname, "ro_flip%d", eid);
                em_ind(g_em->indent);
                fprintf(g_em->out, "RoFlip %s = {0}; ro_flip_reset(&%s, %d);\n", fname, fname, s->dev_kind);
                if (g_em->flip_depth < 16) {
                    g_em->flip_handles[g_em->flip_depth] = xstrdup(fname);
                    g_em->flip_depth++;
                }
            }
            em_var_push_scope();
            em_stmt(s->body);
            em_var_pop_scope();
            if (g_em->esp_depth > 0) g_em->esp_depth--;
            if (s->dev_kind >= 4 && g_em->flip_depth > 0) g_em->flip_depth--;
            em_ind(g_em->indent);
            fprintf(g_em->out, "ro_esp_end%d: ; }\n", eid);
            g_em->indent--;
            return;
        }
        case ST_EVERY: {
            int id = em_tmp();
            em_ind(g_em->indent);
            fprintf(g_em->out, "{ int64_t __evs%d = (", id);
            em_expr(s->expr, "i64");
            fprintf(g_em->out, "); int64_t __evc%d = (", id);
            em_expr(s->expr2, "i64");
            fprintf(g_em->out, "); for (int64_t __evk%d = 0; __evk%d < __evc%d; __evk%d++) { if (__evk%d > 0) ro_esp_wait_ms(__evs%d * %dLL);\n",
                    id, id, id, id, id, id, s->esp_arg);
            g_em->indent++;
            em_stmt(s->body);
            g_em->indent--;
            em_ind(g_em->indent);
            fputs("} }\n", g_em->out);
            return;
        }
        case ST_FLIPPER_OP: {
            const char *fh = g_em->flip_depth > 0
                ? g_em->flip_handles[g_em->flip_depth - 1] : "ro_flip_none";
            const char *eh = g_em->esp_depth > 0
                ? g_em->esp_handles[g_em->esp_depth - 1] : "ro_esp_none";
            int rk = flip_result_kind(s->flip_op);
            int okind = flip_operand_kind(s->flip_op);
            em_ind(g_em->indent);
            if (rk == FRK_STRING) {
                fprintf(g_em->out, "char* v_%s = ro_flip_report(&%s, &%s, %d, %d, ",
                        s->name, fh, eh, s->flip_op, s->esp_arg);
            } else if (rk == FRK_I64) {
                fprintf(g_em->out, "int64_t v_%s = ro_flip_int_value(&%s, &%s, %d, %d, ",
                        s->name, fh, eh, s->flip_op, s->esp_arg);
            } else if (rk == FRK_F64) {
                fprintf(g_em->out, "double v_%s = ro_flip_float_value(&%s, &%s, %d, %d, ",
                        s->name, fh, eh, s->flip_op, s->esp_arg);
            } else if (rk == FRK_BOOL) {
                fprintf(g_em->out, "_Bool v_%s = (_Bool)ro_flip_bool_value(&%s, &%s, %d, %d, ",
                        s->name, fh, eh, s->flip_op, s->esp_arg);
            } else if (rk == FRK_LIST) {
                em_emit_struct_for("[string]");
                fprintf(g_em->out, "struct Arr_string* v_%s = ro_flip_list_values(&%s, %d);\n",
                        s->name, fh, s->flip_op);
                em_var_declare_mut(s->name, "[string]", 1);
                { char vb[512]; snprintf(vb, sizeof vb, "v_%s", s->name); em_owned_add_force(vb, "[string]", 1); }
                return;
            } else {
                fprintf(g_em->out, "ro_flip_act(&%s, &%s, %d, %d, ", fh, eh, s->flip_op, s->esp_arg);
            }
            if (okind == FOK_STR1 || okind == FOK_STR2) {
                fputc('(', g_em->out);
                em_expr(s->expr, "string");
                fputc(')', g_em->out);
            } else {
                fputs("NULL", g_em->out);
            }
            fputs(", ", g_em->out);
            if (okind == FOK_STR2) {
                fputc('(', g_em->out);
                em_expr(s->expr2, "string");
                fputc(')', g_em->out);
            } else {
                fputs("NULL", g_em->out);
            }
            fputs(", ", g_em->out);
            if (okind == FOK_INT1) {
                fputs("(int64_t)(", g_em->out);
                em_expr(s->expr, "i64");
                fputc(')', g_em->out);
            } else {
                fputs("0", g_em->out);
            }
            fputs(");\n", g_em->out);
            if (rk == FRK_STRING) {
                em_var_declare_mut(s->name, "string", 1);
                { char vb[512]; snprintf(vb, sizeof vb, "v_%s", s->name); em_owned_add_force(vb, "string", 1); }
            } else if (rk == FRK_I64) {
                em_var_declare_mut(s->name, "i64", 1);
            } else if (rk == FRK_F64) {
                em_var_declare_mut(s->name, "f64", 1);
            } else if (rk == FRK_BOOL) {
                em_var_declare_mut(s->name, "bool", 1);
            }
            return;
        }
        case ST_ESP_OP: {
            const char *h = g_em->esp_depth > 0
                ? g_em->esp_handles[g_em->esp_depth - 1] : "ro_esp_none";
            int topid = g_em->esp_depth > 0 ? g_em->esp_ids[g_em->esp_depth - 1] : 0;
            em_ind(g_em->indent);
            switch (s->esp_op) {
                case ESP_PIN_MODE:
                    fprintf(g_em->out, "ro_esp_pin_mode(&%s, (", h);
                    em_expr(s->expr, "i64");
                    fprintf(g_em->out, "), %d);\n", s->esp_arg);
                    break;
                case ESP_WRITE:
                    fprintf(g_em->out, "ro_esp_write(&%s, (", h);
                    em_expr(s->expr, "i64");
                    fprintf(g_em->out, "), %d);\n", s->esp_arg);
                    break;
                case ESP_READ:
                    fprintf(g_em->out, "_Bool v_%s = (_Bool)ro_esp_read(&%s, (", s->name, h);
                    em_expr(s->expr, "i64");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "bool", 1);
                    break;
                case ESP_PWM:
                    fprintf(g_em->out, "ro_esp_pwm(&%s, (", h);
                    em_expr(s->expr, "i64");
                    fputs("), (", g_em->out);
                    em_expr(s->expr2, "i64");
                    fputs("));\n", g_em->out);
                    break;
                case ESP_SET_ANALOG:
                    fprintf(g_em->out, "ro_esp_set_analog(&%s, (", h);
                    em_expr(s->expr, "i64");
                    fputs("), (", g_em->out);
                    em_expr(s->expr2, "i64");
                    fputs("));\n", g_em->out);
                    break;
                case ESP_READ_ANALOG:
                    fprintf(g_em->out, "int64_t v_%s = ro_esp_read_analog(&%s, (", s->name, h);
                    em_expr(s->expr, "i64");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "i64", 1);
                    break;
                case ESP_SET_DAC:
                    fprintf(g_em->out, "ro_esp_set_dac(&%s, (", h);
                    em_expr(s->expr, "i64");
                    fputs("), (", g_em->out);
                    em_expr(s->expr2, "i64");
                    fputs("));\n", g_em->out);
                    break;
                case ESP_TOUCH:
                    fprintf(g_em->out, "ro_esp_touch(&%s, (", h);
                    em_expr(s->expr, "i64");
                    fputs("), 1);\n", g_em->out);
                    break;
                case ESP_RELEASE_TOUCH:
                    fprintf(g_em->out, "ro_esp_touch(&%s, (", h);
                    em_expr(s->expr, "i64");
                    fputs("), 0);\n", g_em->out);
                    break;
                case ESP_READ_TOUCH:
                    fprintf(g_em->out, "_Bool v_%s = (_Bool)ro_esp_read_touch(&%s, (", s->name, h);
                    em_expr(s->expr, "i64");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "bool", 1);
                    break;
                case ESP_READ_TEMP:
                    fprintf(g_em->out, "double v_%s = ro_esp_get_temp(&%s);\n", s->name, h);
                    em_var_declare_mut(s->name, "f64", 1);
                    break;
                case ESP_SET_TEMP:
                    fprintf(g_em->out, "ro_esp_set_temp(&%s, (double)(", h);
                    em_expr(s->expr, "f64");
                    fputs("));\n", g_em->out);
                    break;
                case ESP_READ_HALL:
                    fprintf(g_em->out, "int64_t v_%s = ro_esp_get_hall(&%s);\n", s->name, h);
                    em_var_declare_mut(s->name, "i64", 1);
                    break;
                case ESP_SET_HALL:
                    fprintf(g_em->out, "ro_esp_set_hall(&%s, (", h);
                    em_expr(s->expr, "i64");
                    fputs("));\n", g_em->out);
                    break;
                case ESP_WAIT_MS: {
                    int wid = em_tmp();
                    fprintf(g_em->out, "({ int64_t __w%d = (", wid);
                    em_expr(s->expr, "i64");
                    fprintf(g_em->out, "); ro_esp_wait_ms(__w%d * %dLL); });\n", wid, s->esp_arg);
                    break;
                }
                case ESP_DEEP_SLEEP:
                    fprintf(g_em->out, "goto ro_esp_end%d;\n", topid);
                    break;
                case ESP_RESTART:
                    fprintf(g_em->out, "goto ro_esp_top%d;\n", topid);
                    break;
                case ESP_WATCHDOG:
                    fprintf(g_em->out, "%s.watchdog = %d;\n", h, s->esp_arg);
                    break;
                case ESP_SERIAL_BEGIN:
                    fputs("(void)(", g_em->out);
                    em_expr(s->expr, "i64");
                    fputs(");\n", g_em->out);
                    break;
                case ESP_SERIAL_PRINT: {
                    char *et = em_infer_type(s->expr);
                    if (strcmp(et, "bool") == 0) {
                        fputs("ro_esp_serial_print(((", g_em->out);
                        em_expr(s->expr, "bool");
                        fputs(") ? \"true\" : \"false\"));\n", g_em->out);
                    } else if (strcmp(et, "char") == 0) {
                        fputs("ro_esp_serial_print_char((int64_t)(", g_em->out);
                        em_expr(s->expr, "char");
                        fputs("));\n", g_em->out);
                    } else if (ct_is_float_type(et)) {
                        fputs("ro_esp_serial_print_double((double)(", g_em->out);
                        em_expr(s->expr, et);
                        fputs("));\n", g_em->out);
                    } else if (strcmp(et, "string") == 0) {
                        fputs("ro_esp_serial_print((", g_em->out);
                        em_expr(s->expr, "string");
                        fputs("));\n", g_em->out);
                    } else {
                        fputs("ro_esp_serial_print_int((int64_t)(", g_em->out);
                        em_expr(s->expr, "i64");
                        fputs("));\n", g_em->out);
                    }
                    free(et);
                    break;
                }
                case ESP_SERIAL_READ: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_esp_serial_read();\n", s->name);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case ESP_I2C_BEGIN:
                    fputs("/* i2c begin */\n", g_em->out);
                    break;
                case ESP_I2C_SEND:
                    fprintf(g_em->out, "ro_esp_i2c_send(&%s, (", h);
                    em_expr(s->expr, "i64");
                    fputs("), (", g_em->out);
                    em_expr(s->expr2, "string");
                    fputs("));\n", g_em->out);
                    break;
                case ESP_I2C_RECV: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_esp_i2c_recv(&%s, (", s->name, h);
                    em_expr(s->expr, "i64");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case ESP_I2C_SIM:
                    fprintf(g_em->out, "ro_esp_i2c_sim(&%s, (", h);
                    em_expr(s->expr, "i64");
                    fputs("), (", g_em->out);
                    em_expr(s->expr2, "string");
                    fputs("));\n", g_em->out);
                    break;
                case ESP_SPI_BEGIN:
                    fputs("/* spi begin */\n", g_em->out);
                    break;
                case ESP_SPI_SEND:
                    fprintf(g_em->out, "ro_esp_spi_send(&%s, (", h);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    break;
                case ESP_SPI_RECV: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_esp_spi_recv(&%s);\n", s->name, h);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case ESP_WIFI_CONNECT:
                    fputs("({ (void)(", g_em->out);
                    em_expr(s->expr, "string");
                    fputs("); (void)(", g_em->out);
                    em_expr(s->expr2, "string");
                    fprintf(g_em->out, "); ro_esp_wifi_connect(&%s); });\n", h);
                    break;
                case ESP_WIFI_HOTSPOT:
                    fputs("({ (void)(", g_em->out);
                    em_expr(s->expr, "string");
                    fputs("); (void)(", g_em->out);
                    em_expr(s->expr2, "string");
                    fprintf(g_em->out, "); ro_esp_wifi_hotspot(&%s); });\n", h);
                    break;
                case ESP_WIFI_DISCONNECT:
                    fprintf(g_em->out, "ro_esp_wifi_disconnect(&%s);\n", h);
                    break;
                case ESP_WIFI_STATUS: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_str_box(ro_esp_wifi_status(&%s));\n", s->name, h);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case ESP_BT_ADVERTISE:
                    fprintf(g_em->out, "ro_esp_bt_advertise(&%s, (", h);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    break;
                case ESP_BT_NAME: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_esp_bt_name(&%s);\n", s->name, h);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case ESP_CAMERA_CAPTURE:
                    fprintf(g_em->out, "ro_esp_camera_capture(&%s, (", h);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    break;
                case ESP_CAMERA_LAST: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_esp_camera_last(&%s);\n", s->name, h);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case ESP_DISPLAY_TEXT:
                    fputs("ro_esp_serial_print((", g_em->out);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    break;
                default:
                    fputs("/* esp32 op */\n", g_em->out);
                    break;
            }
            return;
        }
        case ST_SYSPROC_OP: {
            em_ind(g_em->indent);
            switch (s->sys_op) {
                case SYS_EXIT:
                    if (s->expr) {
                        fputs("ro_sys_exit((int64_t)(", g_em->out);
                        em_expr(s->expr, "i64");
                        fputs("));\n", g_em->out);
                    } else {
                        fputs("ro_sys_exit(0);\n", g_em->out);
                    }
                    break;
                case SYS_ARGUMENTS: {
                    int id = em_tmp();
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    em_emit_struct_for("[string]");
                    fprintf(g_em->out, "struct Arr_string* v_%s;\n", s->name);
                    em_var_declare_mut(s->name, "[string]", 1);
                    em_owned_add_force(vb, "[string]", 1);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "{ int64_t __sn%d = 0; char **__si%d = ro_sys_arguments(&__sn%d); ", id, id, id);
                    fprintf(g_em->out, "v_%s = xmalloc(sizeof(struct Arr_string)); v_%s->count = __sn%d; v_%s->cap = __sn%d; v_%s->refcount = 1; ", s->name, s->name, id, s->name, id, s->name);
                    fprintf(g_em->out, "v_%s->elems = xmalloc(sizeof(char*) * (size_t)(__sn%d > 0 ? __sn%d : 1)); ", s->name, id, id);
                    fprintf(g_em->out, "for (int64_t __sk%d = 0; __sk%d < __sn%d; __sk%d++) { v_%s->elems[__sk%d] = ro_str_box(__si%d[__sk%d]); free(__si%d[__sk%d]); } free(__si%d); }\n",
                            id, id, id, id, s->name, id, id, id, id, id, id);
                    break;
                }
                case SYS_ARGUMENT_COUNT:
                    fprintf(g_em->out, "int64_t v_%s = ro_argc > 1 ? (int64_t)ro_argc - 1 : 0;\n", s->name);
                    em_var_declare_mut(s->name, "i64", 1);
                    break;
                case SYS_PLATFORM:
                    fprintf(g_em->out, "char* v_%s = ro_str_box(ro_sys_platform());\n", s->name);
                    em_var_declare_mut(s->name, "string", 1);
                    { char vb2[512]; snprintf(vb2, sizeof vb2, "v_%s", s->name); em_owned_add_force(vb2, "string", 1); }
                    break;
                case SYS_MACHINE:
                    fprintf(g_em->out, "char* v_%s = ro_str_box(ro_sys_uname_field(1));\n", s->name);
                    em_var_declare_mut(s->name, "string", 1);
                    { char vb2[512]; snprintf(vb2, sizeof vb2, "v_%s", s->name); em_owned_add_force(vb2, "string", 1); }
                    break;
                case SYS_SYSTEM_NAME:
                    fprintf(g_em->out, "char* v_%s = ro_str_box(ro_sys_uname_field(0));\n", s->name);
                    em_var_declare_mut(s->name, "string", 1);
                    { char vb2[512]; snprintf(vb2, sizeof vb2, "v_%s", s->name); em_owned_add_force(vb2, "string", 1); }
                    break;
                case SYS_NODE_NAME:
                    fprintf(g_em->out, "char* v_%s = ro_str_box(ro_sys_uname_field(2));\n", s->name);
                    em_var_declare_mut(s->name, "string", 1);
                    { char vb2[512]; snprintf(vb2, sizeof vb2, "v_%s", s->name); em_owned_add_force(vb2, "string", 1); }
                    break;
                case SYS_KERNEL_RELEASE:
                    fprintf(g_em->out, "char* v_%s = ro_str_box(ro_sys_uname_field(3));\n", s->name);
                    em_var_declare_mut(s->name, "string", 1);
                    { char vb2[512]; snprintf(vb2, sizeof vb2, "v_%s", s->name); em_owned_add_force(vb2, "string", 1); }
                    break;
                case SYS_KERNEL_VERSION:
                    fprintf(g_em->out, "char* v_%s = ro_str_box(ro_sys_uname_field(4));\n", s->name);
                    em_var_declare_mut(s->name, "string", 1);
                    { char vb2[512]; snprintf(vb2, sizeof vb2, "v_%s", s->name); em_owned_add_force(vb2, "string", 1); }
                    break;
                case SYS_PROCESSOR_COUNT:
                    fprintf(g_em->out, "int64_t v_%s = ro_sys_processor_count();\n", s->name);
                    em_var_declare_mut(s->name, "i64", 1);
                    break;
                case SYS_PROCESS_ID:
                    fprintf(g_em->out, "int64_t v_%s = (int64_t)getpid();\n", s->name);
                    em_var_declare_mut(s->name, "i64", 1);
                    break;
                case SYS_PARENT_ID:
                    fprintf(g_em->out, "int64_t v_%s = (int64_t)getppid();\n", s->name);
                    em_var_declare_mut(s->name, "i64", 1);
                    break;
                case SYS_HOME:
                    fprintf(g_em->out, "char* v_%s = ro_sys_home();\n", s->name);
                    em_var_declare_mut(s->name, "string", 1);
                    { char vb2[512]; snprintf(vb2, sizeof vb2, "v_%s", s->name); em_owned_add_force(vb2, "string", 1); }
                    break;
                case SYS_WORKING_FOLDER:
                    fprintf(g_em->out, "char* v_%s = ro_sys_cwd();\n", s->name);
                    em_var_declare_mut(s->name, "string", 1);
                    { char vb2[512]; snprintf(vb2, sizeof vb2, "v_%s", s->name); em_owned_add_force(vb2, "string", 1); }
                    break;
                case SYS_ENV_GET: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_sys_env_get((", s->name);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case SYS_ENV_SET:
                    fputs("ro_sys_env_set((", g_em->out);
                    em_expr(s->expr, "string");
                    fputs("), (", g_em->out);
                    em_expr(s->expr2, "string");
                    fputs("));\n", g_em->out);
                    break;
                case SYS_RUN_COMMAND:
                    fprintf(g_em->out, "int64_t v_%s = ro_sys_run((", s->name);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "i64", 1);
                    break;
                case SYS_SLEEP: {
                    int wid = em_tmp();
                    fprintf(g_em->out, "({ int64_t __w%d = (", wid);
                    em_expr(s->expr, "i64");
                    fprintf(g_em->out, "); ro_sys_sleep_ms(__w%d * %dLL); });\n", wid, s->esp_arg);
                    break;
                }
                case SYS_IS_FILE:
                    fprintf(g_em->out, "_Bool v_%s = (_Bool)ro_sys_is_file((", s->name);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "bool", 1);
                    break;
                case SYS_IS_FOLDER:
                    fprintf(g_em->out, "_Bool v_%s = (_Bool)ro_sys_is_folder((", s->name);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "bool", 1);
                    break;
                case SYS_FILE_MODIFIED:
                    fprintf(g_em->out, "int64_t v_%s = ro_sys_mtime((", s->name);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "i64", 1);
                    break;
                case SYS_JOIN_PATH: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_sys_join((", s->name);
                    em_expr(s->expr, "string");
                    fputs("), (", g_em->out);
                    em_expr(s->expr2, "string");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case SYS_FOLDER_OF: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_sys_dirname((", s->name);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case SYS_FILE_NAME_OF: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_sys_basename((", s->name);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case SYS_ABSOLUTE_PATH: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_sys_abspath((", s->name);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case SYS_ROLANG_VERSION: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fputs("char* v_", g_em->out);
                    fprintf(g_em->out, "%s = ro_str_box_intern(", s->name);
                    em_c_string(ROLANG_VERSION);
                    fputs(");\n", g_em->out);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case SYS_PROGRAM_PATH: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_str_box(ro_argc > 0 && ro_argv[0] ? ro_argv[0] : \"\");\n", s->name);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case SYS_CHANGE_FOLDER:
                    fputs("ro_sys_chdir((", g_em->out);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    break;
                case SYS_WALK_FOLDER: {
                    int id = em_tmp();
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    em_emit_struct_for("[string]");
                    fprintf(g_em->out, "struct Arr_string* v_%s;\n", s->name);
                    em_var_declare_mut(s->name, "[string]", 1);
                    em_owned_add_force(vb, "[string]", 1);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "{ int64_t __wn%d = 0; char **__wi%d = ro_sys_walk((", id, id);
                    em_expr(s->expr, "string");
                    fprintf(g_em->out, "), &__wn%d); ", id);
                    fprintf(g_em->out, "v_%s = xmalloc(sizeof(struct Arr_string)); v_%s->count = __wn%d; v_%s->cap = __wn%d; v_%s->refcount = 1; ", s->name, s->name, id, s->name, id, s->name);
                    fprintf(g_em->out, "v_%s->elems = xmalloc(sizeof(char*) * (size_t)(__wn%d > 0 ? __wn%d : 1)); ", s->name, id, id);
                    fprintf(g_em->out, "for (int64_t __wk%d = 0; __wk%d < __wn%d; __wk%d++) { v_%s->elems[__wk%d] = ro_str_box(__wi%d[__wk%d]); free(__wi%d[__wk%d]); } free(__wi%d); }\n",
                            id, id, id, id, s->name, id, id, id, id, id, id);
                    break;
                }
                default:
                    fputs("/* systemproc op */\n", g_em->out);
                    break;
            }
            return;
        }
        case ST_CODE_BLOCK: {
            em_ind(g_em->indent);
            fputs("ro_code_run(", g_em->out);
            em_c_string(s->name ? s->name : "");
            fputs(", ", g_em->out);
            em_c_string(s->code_text ? s->code_text : "");
            fputs(");\n", g_em->out);
            return;
        }
        case ST_END_CODE: {
            em_ind(g_em->indent);
            if (g_em->cur_ret_type && strcmp(g_em->cur_ret_type, "code") == 0)
                fputs("__ret_val = ro_code_current(); goto __cleanup;\n", g_em->out);
            else
                fputs("/* end_code */;\n", g_em->out);
            return;
        }
        case ST_SQL_RAW: {
            em_ind(g_em->indent);
            if (s->esp_arg == 1) {
                fputs("ro_sql_open((", g_em->out);
                em_expr(s->expr, "string");
                fputs("));\n", g_em->out);
            } else if (s->esp_arg == 2) {
                fputs("ro_sql_close();\n", g_em->out);
            } else if (s->esp_arg == 3) {
                fputs("ro_sql_exec((", g_em->out);
                em_expr(s->expr, "string");
                fputs("));\n", g_em->out);
            } else {
                fputs("ro_sql_exec(", g_em->out);
                em_c_string(s->sql_tail ? s->sql_tail : "");
                fputs(");\n", g_em->out);
            }
            return;
        }
        case ST_SQL_INSERT: {
            int id = em_tmp();
            char *sql = NULL;
            {
                StrBuf sb = {0};
                sb_puts(&sb, "INSERT INTO ");
                sb_puts(&sb, s->name);
                if (s->sql_col_count > 0) {
                    sb_puts(&sb, " (");
                    for (int i = 0; i < s->sql_col_count; i++) {
                        if (i) sb_puts(&sb, ", ");
                        sb_puts(&sb, s->sql_cols[i]);
                    }
                    sb_putc(&sb, ')');
                }
                sb_puts(&sb, " VALUES (");
                for (int i = 0; i < s->sql_val_count; i++) {
                    if (i) sb_puts(&sb, ", ");
                    sb_putc(&sb, '?');
                }
                sb_putc(&sb, ')');
                sql = sb.buf;
            }
            em_ind(g_em->indent);
            fprintf(g_em->out, "{ void *__st%d = ro_sql_prepare_cached(", id);
            em_c_string(sql ? sql : "");
            fputs("); ", g_em->out);
            free(sql);
            for (int i = 0; i < s->sql_val_count; i++) {
                char *et = em_infer_type(s->sql_vals[i]);
                /* Sprint fusion: sprint("...{}...", pure args) binds from a
                 * stack buffer via one snprintf -- no boxed temp alloc/free
                 * per row. Overflow falls back to the boxed sprint. */
                int fused = 0;
                char *cfmt = NULL;
                Expr *ve = s->sql_vals[i];
                if (et && !strcmp(et, "string") && ve->kind == EX_PRINT &&
                    !strcmp(ve->name, "sprint") && ve->argc >= 1 &&
                    ve->args[0]->kind == EX_STRING && ve->args[0]->str_val) {
                    const char *fm = ve->args[0]->str_val;
                    StrBuf cb = {0};
                    int ph = 0, okf = 1;
                    for (size_t k = 0; fm[k] && okf; k++) {
                        if (fm[k] == '{' && fm[k + 1] == '{') { sb_putc(&cb, '{'); k++; continue; }
                        if (fm[k] == '}' && fm[k + 1] == '}') { sb_putc(&cb, '}'); k++; continue; }
                        if (fm[k] == '{' && fm[k + 1] == '}') {
                            if (ph >= ve->argc - 1) { okf = 0; break; }
                            Expr *ae = ve->args[ph + 1];
                            if (!(ae->kind == EX_VAR || ae->kind == EX_STRING ||
                                  ae->kind == EX_INT || ae->kind == EX_CHAR)) { okf = 0; break; }
                            char *at2 = em_infer_type(ae);
                            if (at2 && ct_is_int_type(at2) && at2[0] != 'u') sb_puts(&cb, "%lld");
                            else if (at2 && ct_is_int_type(at2)) sb_puts(&cb, "%llu");
                            else if (at2 && (!strcmp(at2, "string") || !strcmp(at2, "code"))) sb_puts(&cb, "%s");
                            else okf = 0;
                            free(at2);
                            ph++;
                            k++;
                            continue;
                        }
                        if (fm[k] == '%') sb_putc(&cb, '%');
                        sb_putc(&cb, fm[k]);
                    }
                    if (okf && ph == ve->argc - 1) { fused = 1; cfmt = cb.buf ? cb.buf : xstrdup(""); }
                    else free(cb.buf);
                }
                if (fused) {
                    fprintf(g_em->out, "char __sb%d_%d[512]; char *__sv%d_%d; int __sn%d_%d = snprintf(__sb%d_%d, sizeof __sb%d_%d, ",
                            id, i, id, i, id, i, id, i, id, i);
                    em_c_string(cfmt);
                    for (int ai = 1; ai < ve->argc; ai++) {
                        char *at2 = em_infer_type(ve->args[ai]);
                        fputs(", ", g_em->out);
                        if (at2 && ct_is_int_type(at2) && at2[0] != 'u') {
                            fputs("(long long)(", g_em->out);
                            em_expr(ve->args[ai], "i64");
                            fputc(')', g_em->out);
                        } else if (at2 && ct_is_int_type(at2)) {
                            fputs("(unsigned long long)(", g_em->out);
                            em_expr(ve->args[ai], at2);
                            fputc(')', g_em->out);
                        } else {
                            fputs("((", g_em->out);
                            em_expr(ve->args[ai], "string");
                            fputs(") ? (", g_em->out);
                            em_expr(ve->args[ai], "string");
                            fputs(") : \"\")", g_em->out);
                        }
                        free(at2);
                    }
                    fprintf(g_em->out, "); if (__sn%d_%d >= 512) { __sv%d_%d = (", id, i, id, i);
                    em_expr(ve, "string");
                    fprintf(g_em->out, "); } else { __sv%d_%d = __sb%d_%d; } ro_sql_bind_text(__st%d, %d, __sv%d_%d); ",
                            id, i, id, i, id, i + 1, id, i);
                    free(cfmt);
                    free(et);
                    continue;
                }
                fprintf(g_em->out, "%s __sv%d_%d = (", em_ctype(et), id, i);
                em_expr(s->sql_vals[i], et);
                if (strcmp(et, "string") == 0)
                    fprintf(g_em->out, "); ro_sql_bind_text(__st%d, %d, __sv%d_%d); ", id, i + 1, id, i);
                else if (ct_is_float_type(et))
                    fprintf(g_em->out, "); ro_sql_bind_double(__st%d, %d, (double)__sv%d_%d); ", id, i + 1, id, i);
                else
                    fprintf(g_em->out, "); ro_sql_bind_int(__st%d, %d, (int64_t)__sv%d_%d); ", id, i + 1, id, i);
                free(et);
            }
            fprintf(g_em->out, "ro_sql_step(__st%d); }\n", id);
            return;
        }
        case ST_SQL_SELECT: {
            int id = em_tmp();
            em_ind(g_em->indent);
            fprintf(g_em->out, "{ void *__st%d = ro_sql_prepare(", id);
            em_c_string(s->sql_tail ? s->sql_tail : "");
            fputs(");\n", g_em->out);
            em_var_push_scope();
            for (int i = 0; i < s->sql_col_count; i++) {
                em_ind(g_em->indent);
                fprintf(g_em->out, "RoVal v_%s;\n", s->sql_cols[i]);
                em_var_declare_mut(s->sql_cols[i], "unknown", 1);
                em_var_mark_rowval(s->sql_cols[i]);
            }
            em_ind(g_em->indent);
            fprintf(g_em->out, "while (ro_sql_step(__st%d) == 100) {\n", id);
            g_em->indent++;
            for (int i = 0; i < s->sql_col_count; i++) {
                em_ind(g_em->indent);
                fprintf(g_em->out, "v_%s = ro_sql_column(__st%d, %d);\n", s->sql_cols[i], id, i);
            }
            em_stmt(s->body);
            g_em->indent--;
            em_ind(g_em->indent);
            fputs("}\n", g_em->out);
            em_ind(g_em->indent);
            fprintf(g_em->out, "ro_sql_finalize(__st%d); }\n", id);
            em_var_pop_scope();
            return;
        }
        case ST_CONC_OP: {
            const char *declpfx = g_em->in_globinit ? "" : "void* ";
            (void)declpfx;
            switch (s->conc_op) {
                case CONC_LAUNCH: {
                    FuncDef *fn = find_function(s->expr ? s->expr->name : "");
                    if (!fn || !s->expr) {
                        fputs("/* conc launch: unknown function */\n", g_em->out);
                        break;
                    }
                    const char *ret = fn->ret_type ? fn->ret_type : "void";
                    int entry = em_emit_job_entry(fn, s->conc_kind);
                    int lid = em_tmp();
                    char boxbuf[96];
                    snprintf(boxbuf, sizeof boxbuf, "__box%d", lid);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "RoJobArgs%d *__ja%d = xmalloc(sizeof(RoJobArgs%d));\n", entry, lid, entry);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "RoJob *__box%d = ro_job_new(%d); __ja%d->box = __box%d;\n",
                            lid, s->conc_kind, lid, lid);
                    if (s->conc_kind == CONC_K_TIMER) {
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "__ja%d->delay_ms = (int64_t)(", lid);
                        em_expr(s->expr2, "i64");
                        fprintf(g_em->out, ") * %d;\n", s->esp_arg);
                    }
                    for (int i = 0; i < fn->param_count; i++) {
                        const char *pt = fn->param_types[i];
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "__ja%d->a%d = (", lid, i);
                        if (i < s->expr->argc) em_expr(s->expr->args[i], pt);
                        else fputs("0", g_em->out);
                        fputs(");\n", g_em->out);
                        if (i < s->expr->argc && em_is_owned_type(pt) &&
                            ((s->expr->args[i]->kind == EX_VAR || s->expr->args[i]->kind == EX_FIELD ||
                              s->expr->args[i]->kind == EX_INDEX || s->expr->args[i]->kind == EX_TRY ||
                              s->expr->args[i]->kind == EX_METHOD) &&
                             !em_produces_owned(s->expr->args[i]))) {
                            char abuf[96];
                            snprintf(abuf, sizeof abuf, "__ja%d->a%d", lid, i);
                            char *rc = em_retain_call(pt, abuf);
                            if (rc) {
                                em_ind(g_em->indent);
                                fprintf(g_em->out, "%s;\n", rc);
                                free(rc);
                            }
                        }
                    }
                    if (s->conc_kind == CONC_K_PROCESS) {
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "int __fds%d[2]; if (pipe(__fds%d) != 0) ro_conc_die(\"state\", \"could not create a pipe for the process\");\n", lid, lid);
                        em_ind(g_em->indent);
                        fputs("fflush(NULL);\n", g_em->out);
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "__box%d->write_fd = __fds%d[1];\n", lid, lid);
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "pid_t __pid%d = ro_conc_fork(); if (__pid%d < 0) ro_conc_die(\"state\", \"could not start the process\");\n", lid, lid);
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "if (__pid%d == 0) { close(__fds%d[0]);\n#ifndef _WIN32\n" "signal(SIGPIPE, SIG_IGN);\n" "#endif\n" "ro_job_entry%d(__ja%d); _exit(127); }\n",
                                lid, lid, entry, lid);
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "close(__fds%d[1]); __box%d->pid = __pid%d; __box%d->read_fd = __fds%d[0];\n",
                                lid, lid, lid, lid, lid);
                        for (int i = 0; i < fn->param_count; i++) {
                            const char *pt = fn->param_types[i];
                            if (!em_is_owned_type(pt)) continue;
                            char abuf[96];
                            snprintf(abuf, sizeof abuf, "__ja%d->a%d", lid, i);
                            char *rel = em_release_call(pt, abuf);
                            if (rel) {
                                em_ind(g_em->indent);
                                fprintf(g_em->out, "%s;\n", rel);
                                free(rel);
                            }
                        }
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "free(__ja%d);\n", lid);
                    } else {
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "ro_job_start_thread(__box%d, ro_job_entry%d, __ja%d);\n", lid, entry, lid);
                    }
                    if (s->name) {
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "%sv_%s = %s;\n", declpfx, s->name, boxbuf);
                        em_var_declare_mut(s->name, "job", 1);
                        em_var_mark_job(s->name, ret, s->conc_kind);
                        {
                            char vb[512];
                            snprintf(vb, sizeof vb, "v_%s", s->name);
                            em_owned_add_force(vb, "job", 1);
                        }
                    }
                    break;
                }
                case CONC_WAIT: case CONC_AWAIT: case CONC_RESULT: {
                    const char *jret = em_var_job_ret(s->name);
                    int jkind = em_var_job_kind(s->name);
                    if (s->conc_result) {
                        if (!jret) jret = "unknown";
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "%s v_%s = ", em_ctype(jret), s->conc_result);
                        {
                            char jb[600];
                            snprintf(jb, sizeof jb, "v_%s", s->name);
                            em_emit_conc_result_expr(jb, jret, jkind,
                                                     s->conc_op == CONC_RESULT ? NULL : s->expr,
                                                     s->esp_arg);
                        }
                        fputs(";\n", g_em->out);
                        em_var_declare_mut(s->conc_result, jret, 1);
                        if (em_is_owned_type(jret)) {
                            char vb[512];
                            snprintf(vb, sizeof vb, "v_%s", s->conc_result);
                            em_owned_add_force(vb, jret, 1);
                            char *rc = em_retain_call(jret, vb);
                            if (rc) {
                                em_ind(g_em->indent);
                                fprintf(g_em->out, "%s;\n", rc);
                                free(rc);
                            }
                        }
                    } else if (s->conc_has_timeout && s->expr) {
                        int id = em_tmp();
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "({ int64_t __wt%d = (int64_t)(", id);
                        em_expr(s->expr, "i64");
                        fprintf(g_em->out, ") * %d; if (!ro_job_wait_timeout((RoJob *)v_%s, __wt%d)) { char __cb%d[256]; snprintf(__cb%d, sizeof __cb%d, \"job did not finish within %%lld milliseconds\", (long long)__wt%d); ro_conc_die(\"state\", __cb%d); } });\n",
                                s->esp_arg, s->name, id, id, id, id, id, id);
                    } else {
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "(void)ro_job_wait_timeout((RoJob *)v_%s, -1);\n", s->name);
                    }
                    break;
                }
                case CONC_GATHER: {
                    const char *unified = "unknown";
                    for (int i = 0; i < s->conc_name_count; i++) {
                        const char *jr = em_var_job_ret(s->conc_names[i]);
                        if (jr) { unified = jr; break; }
                    }
                    char *arrtype = xmalloc(strlen(unified) + 3);
                    sprintf(arrtype, "[%s]", unified);
                    char *sname = em_array_struct_name(arrtype);
                    em_emit_struct_for(arrtype);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "struct %s* v_%s;\n", sname, s->name);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "{ v_%s = xmalloc(sizeof(struct %s)); v_%s->count = %d; v_%s->cap = %d; v_%s->refcount = 1; v_%s->elems = xmalloc(sizeof(%s) * (%d > 0 ? %d : 1)); }\n",
                            s->name, sname, s->name, s->conc_name_count, s->name, s->conc_name_count,
                            s->name, s->name, em_ctype(unified), s->conc_name_count, s->conc_name_count);
                    for (int i = 0; i < s->conc_name_count; i++) {
                        const char *jr = em_var_job_ret(s->conc_names[i]);
                        int jk = em_var_job_kind(s->conc_names[i]);
                        if (!jr) jr = unified;
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "v_%s->elems[%d] = ", s->name, i);
                        int cast_num = strcmp(jr, unified) != 0 && ct_is_numeric(jr) && ct_is_numeric(unified);
                        if (cast_num) fprintf(g_em->out, "(%s)(", em_ctype(unified));
                        {
                            char jb[600];
                            snprintf(jb, sizeof jb, "v_%s", s->conc_names[i]);
                            em_emit_conc_result_expr(jb, jr, jk, NULL, 0);
                        }
                        if (cast_num) fputc(')', g_em->out);
                        fputs(";\n", g_em->out);
                        if (em_is_owned_type(unified)) {
                            char eb[1024];
                            snprintf(eb, sizeof eb, "v_%s->elems[%d]", s->name, i);
                            char *rc = em_retain_call(unified, eb);
                            if (rc) {
                                em_ind(g_em->indent);
                                fprintf(g_em->out, "%s;\n", rc);
                                free(rc);
                            }
                        }
                    }
                    em_var_declare_mut(s->name, arrtype, 1);
                    {
                        char vb[512];
                        snprintf(vb, sizeof vb, "v_%s", s->name);
                        em_owned_add_force(vb, arrtype, 1);
                    }
                    free(sname);
                    free(arrtype);
                    break;
                }
                case CONC_CANCEL: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_job_cancel((RoJob *)v_%s);\n", s->name);
                    break;
                }
                case CONC_SLEEP: {
                    em_ind(g_em->indent);
                    fputs("ro_job_sleep_ms((int64_t)((double)(", g_em->out);
                    em_expr(s->expr, "f64");
                    fprintf(g_em->out, ") * %d));\n", s->esp_arg);
                    break;
                }
                case CONC_SHARED_DECL: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "%sv_%s = ro_shared_new((int64_t)(", declpfx, s->name);
                    em_expr(s->expr, "i64");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "shared", 1);
                    break;
                }
                case CONC_INCREASE: case CONC_DECREASE: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_shared_add((RoShared *)v_%s, ", s->name);
                    if (s->conc_op == CONC_DECREASE) fputs("-", g_em->out);
                    fputs("(int64_t)(", g_em->out);
                    em_expr(s->expr, "i64");
                    fputs("));\n", g_em->out);
                    break;
                }
                case CONC_SET_SHARED: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_shared_set((RoShared *)v_%s, (int64_t)(", s->name);
                    em_expr(s->expr, "i64");
                    fputs("));\n", g_em->out);
                    break;
                }
                case CONC_READ_SHARED: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "int64_t v_%s = ro_shared_read((RoShared *)v_%s);\n",
                            s->conc_result, s->name);
                    em_var_declare_mut(s->conc_result, "i64", 1);
                    break;
                }
                case CONC_MAKE_LOCK: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "%sv_%s = ro_lock_new();\n", declpfx, s->name);
                    em_var_declare_mut(s->name, "lock", 1);
                    { char vb[512]; snprintf(vb, sizeof vb, "v_%s", s->name); em_owned_add_force(vb, "lock", 1); }
                    break;
                }
                case CONC_MAKE_EVENT: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "%sv_%s = ro_event_new();\n", declpfx, s->name);
                    em_var_declare_mut(s->name, "event", 1);
                    { char vb[512]; snprintf(vb, sizeof vb, "v_%s", s->name); em_owned_add_force(vb, "event", 1); }
                    break;
                }
                case CONC_MAKE_SEMAPHORE: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "%sv_%s = ro_sem_new((int64_t)(", declpfx, s->name);
                    em_expr(s->expr, "i64");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "semaphore", 1);
                    { char vb[512]; snprintf(vb, sizeof vb, "v_%s", s->name); em_owned_add_force(vb, "semaphore", 1); }
                    break;
                }
                case CONC_MAKE_CONDITION: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "%sv_%s = ro_cond_new((RoLock *)v_%s);\n", declpfx,
                            s->name, s->target ? s->target->name : "");
                    em_var_declare_mut(s->name, "condition", 1);
                    { char vb[512]; snprintf(vb, sizeof vb, "v_%s", s->name); em_owned_add_force(vb, "condition", 1); }
                    break;
                }
                case CONC_MAKE_BARRIER: {
                    int id = em_tmp();
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "%sv_%s = ({ int64_t __bc%d = (int64_t)(", declpfx, s->name, id);
                    em_expr(s->expr, "i64");
                    fprintf(g_em->out, "); if (__bc%d < 1) ro_conc_die(\"state\", \"barrier size must be positive\"); ro_barrier_new((int)__bc%d); });\n", id, id);
                    em_var_declare_mut(s->name, "barrier", 1);
                    { char vb[512]; snprintf(vb, sizeof vb, "v_%s", s->name); em_owned_add_force(vb, "barrier", 1); }
                    break;
                }
                case CONC_MAKE_QUEUE: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "%sv_%s = ro_queue_new();\n", declpfx, s->name);
                    em_var_declare_mut(s->name, "queue", 1);
                    { char vb[512]; snprintf(vb, sizeof vb, "v_%s", s->name); em_owned_add_force(vb, "queue", 1); }
                    break;
                }
                case CONC_LOCK: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_lock_op((RoLock *)v_%s);\n", s->name);
                    break;
                }
                case CONC_UNLOCK: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_unlock_op((RoLock *)v_%s);\n", s->name);
                    break;
                }
                case CONC_SIGNAL: {
                    const char *vt = em_var_type(s->name);
                    em_ind(g_em->indent);
                    if (vt && strcmp(vt, "condition") == 0)
                        fprintf(g_em->out, "ro_cond_signal_op((RoCond *)v_%s, \"signal a condition\");\n", s->name);
                    else
                        fprintf(g_em->out, "ro_event_signal((RoEvent *)v_%s);\n", s->name);
                    break;
                }
                case CONC_CLEAR_EVENT: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_event_clear((RoEvent *)v_%s);\n", s->name);
                    break;
                }
                case CONC_WAIT_SIGNAL: {
                    if (s->conc_result) {
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "_Bool v_%s = ro_event_wait((RoEvent *)v_%s, ", s->conc_result, s->name);
                        if (s->conc_has_timeout && s->expr) {
                            fputs("(int64_t)(", g_em->out);
                            em_expr(s->expr, "i64");
                            fprintf(g_em->out, ") * %d", s->esp_arg);
                        } else fputs("-1", g_em->out);
                        fputs(");\n", g_em->out);
                        em_var_declare_mut(s->conc_result, "bool", 1);
                    } else if (s->conc_has_timeout) {
                        int id = em_tmp();
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "({ int64_t __et%d = (int64_t)(", id);
                        em_expr(s->expr, "i64");
                        fprintf(g_em->out, ") * %d; if (!ro_event_wait((RoEvent *)v_%s, __et%d)) { char __eb%d[256]; snprintf(__eb%d, sizeof __eb%d, \"event did not signal within %%lld milliseconds\", (long long)__et%d); ro_conc_die(\"state\", __eb%d); } });\n",
                                s->esp_arg, s->name, id, id, id, id, id, id);
                    } else {
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "(void)ro_event_wait((RoEvent *)v_%s, -1);\n", s->name);
                    }
                    break;
                }
                case CONC_ACQUIRE: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_sem_acquire((RoSem *)v_%s);\n", s->name);
                    break;
                }
                case CONC_RELEASE_SEM: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_sem_give((RoSem *)v_%s);\n", s->name);
                    break;
                }
                case CONC_WAIT_CONDITION: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_cond_wait_op((RoCond *)v_%s);\n", s->name);
                    break;
                }
                case CONC_SIGNAL_CONDITION: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_cond_signal_op((RoCond *)v_%s, \"signal a condition\");\n", s->name);
                    break;
                }
                case CONC_BROADCAST_CONDITION: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_cond_signal_op((RoCond *)v_%s, \"broadcast a condition\");\n", s->name);
                    break;
                }
                case CONC_WAIT_BARRIER: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_barrier_wait((RoBarrier *)v_%s);\n", s->name);
                    break;
                }
                case CONC_PUT_QUEUE: {
                    char *t = em_infer_type(s->expr);
                    em_ind(g_em->indent);
                    if (em_is_ref_type(t)) {
                        int id = em_tmp();
                        fprintf(g_em->out, "({ %s __q%d = (", em_ctype(t), id);
                        em_expr(s->expr, t);
                        fprintf(g_em->out, "); ");
                        if ((s->expr->kind == EX_VAR || s->expr->kind == EX_FIELD ||
                             s->expr->kind == EX_INDEX || s->expr->kind == EX_TRY ||
                             s->expr->kind == EX_METHOD) && !em_produces_owned(s->expr)) {
                            char qb[64];
                            snprintf(qb, sizeof qb, "__q%d", id);
                            char *rc = em_retain_call(t, qb);
                            if (rc) { fprintf(g_em->out, "%s; ", rc); free(rc); }
                        }
                        fprintf(g_em->out, "ro_queue_put((RoQueue *)v_%s, ", s->name);
                        { char qb[64]; snprintf(qb, sizeof qb, "__q%d", id); em_emit_box_c(qb, t); }
                        fputs("); })\n", g_em->out);
                        (void)id;
                    } else {
                        fprintf(g_em->out, "ro_queue_put((RoQueue *)v_%s, (", s->name);
                        em_boxed(s->expr);
                        fputs("));\n", g_em->out);
                    }
                    free(t);
                    break;
                }
                case CONC_TAKE_QUEUE: {
                    int id = em_tmp();
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "RoVal v_%s;\n", s->conc_result);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "if (!ro_queue_take((RoQueue *)v_%s, &v_%s, ", s->name, s->conc_result);
                    if (s->conc_has_timeout && s->expr) {
                        fputs("(int64_t)(", g_em->out);
                        em_expr(s->expr, "i64");
                        fprintf(g_em->out, ") * %d", s->esp_arg);
                    } else fputs("-1", g_em->out);
                    fputs(")) ro_conc_die(\"state\", \"queue is empty\");\n", g_em->out);
                    em_var_declare_mut(s->conc_result, "unknown", 1);
                    em_var_mark_rowval(s->conc_result);
                    break;
                }
                case CONC_QUEUE_SIZE: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "int64_t v_%s = ro_queue_size((RoQueue *)v_%s);\n",
                            s->conc_result, s->name);
                    em_var_declare_mut(s->conc_result, "i64", 1);
                    break;
                }
                case CONC_WORKER_COUNT: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "int64_t v_%s = ro_worker_count();\n", s->conc_result);
                    em_var_declare_mut(s->conc_result, "i64", 1);
                    break;
                }
                case CONC_CURRENT_WORKER: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "int64_t v_%s = ro_current_worker();\n", s->conc_result);
                    em_var_declare_mut(s->conc_result, "i64", 1);
                    break;
                }
                case CONC_JOB_ALIVE: {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "_Bool v_%s = ro_job_alive((RoJob *)v_%s);\n",
                            s->conc_result, s->name);
                    em_var_declare_mut(s->conc_result, "bool", 1);
                    break;
                }
                case CONC_PARALLEL: {
                    FuncDef *fn = find_function(s->name);
                    if (!fn) {
                        fputs("/* conc parallel: unknown function */\n", g_em->out);
                        break;
                    }
                    const char *ret = fn->ret_type ? fn->ret_type : "void";
                    const char *pt = fn->param_count > 0 ? fn->param_types[0] : "unknown";
                    char *intype = em_infer_type(s->expr);
                    char *arrtype;
                    {
                        char *tmp = xmalloc(strlen(ret) + 3);
                        sprintf(tmp, "[%s]", ret);
                        arrtype = tmp;
                    }
                    char *osname = em_array_struct_name(arrtype);
                    em_emit_struct_for(intype);
                    em_emit_struct_for(arrtype);
                    int entry = em_emit_job_entry(fn, s->conc_kind);
                    int lid = em_tmp();
                    int id = lid;
                    (void)id;
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "struct %s* v_%s = ({ %s __in%d = (", osname, s->conc_result, em_ctype(intype), lid);
                    em_expr(s->expr, intype);
                    fprintf(g_em->out, "); struct %s *__out%d = xmalloc(sizeof(struct %s)); __out%d->count = __in%d->count; __out%d->cap = __in%d->count; __out%d->refcount = 1; __out%d->elems = xmalloc(sizeof(%s) * (size_t)(__in%d->count > 0 ? __in%d->count : 1)); ",
                            osname, lid, osname, lid, lid, lid, lid, lid, lid, em_ctype(ret), lid, lid);
                    fprintf(g_em->out, "RoJob **__jobs%d = xmalloc(sizeof(RoJob *) * (size_t)(__in%d->count > 0 ? __in%d->count : 1)); ",
                            lid, lid, lid);
                    fprintf(g_em->out, "for (int64_t __base%d = 0; __base%d < __in%d->count; __base%d += 32) { int64_t __end%d = __base%d + 32 < __in%d->count ? __base%d + 32 : __in%d->count; ",
                            lid, lid, lid, lid, lid, lid, lid, lid, lid);
                    fprintf(g_em->out, "for (int64_t __k%d = __base%d; __k%d < __end%d; __k%d++) { ", lid, lid, lid, lid, lid);
                    fprintf(g_em->out, "RoJobArgs%d *__ja%d = xmalloc(sizeof(RoJobArgs%d)); __ja%d->box = ro_job_new(%d); __jobs%d[__k%d] = __ja%d->box; __ja%d->a0 = (%s)__in%d->elems[__k%d]; ",
                            entry, lid, entry, lid, s->conc_kind, lid, lid, lid, lid, em_ctype(pt), lid, lid);
                    if (em_is_owned_type(pt)) {
                        char abuf[96];
                        snprintf(abuf, sizeof abuf, "__ja%d->a0", lid);
                        char *rc = em_retain_call(pt, abuf);
                        if (rc) { fprintf(g_em->out, "%s; ", rc); free(rc); }
                    }
                    if (s->conc_kind == CONC_K_PROCESS) {
                        fprintf(g_em->out, "int __fds%d[2]; if (pipe(__fds%d) != 0) ro_conc_die(\"state\", \"could not create a pipe for the process\"); fflush(NULL); __ja%d->box->write_fd = __fds%d[1]; pid_t __pid%d = ro_conc_fork(); if (__pid%d < 0) ro_conc_die(\"state\", \"could not start the process\"); if (__pid%d == 0) { close(__fds%d[0]);\n#ifndef _WIN32\n" "signal(SIGPIPE, SIG_IGN);\n" "#endif\n" "ro_job_entry%d(__ja%d); _exit(127); } close(__fds%d[1]); __ja%d->box->pid = __pid%d; __ja%d->box->read_fd = __fds%d[0]; ",
                                lid, lid, lid, lid, lid, lid, lid, lid, entry, lid, lid, lid, lid, lid, lid);
                        if (em_is_owned_type(pt)) {
                            char abuf[96];
                            snprintf(abuf, sizeof abuf, "__ja%d->a0", lid);
                            char *rel = em_release_call(pt, abuf);
                            if (rel) { fprintf(g_em->out, "%s; ", rel); free(rel); }
                        }
                        fprintf(g_em->out, "free(__ja%d); ", lid);
                    } else {
                        fprintf(g_em->out, "ro_job_start_thread(__ja%d->box, ro_job_entry%d, __ja%d); ", lid, entry, lid);
                    }
                    fprintf(g_em->out, "} ");
                    fprintf(g_em->out, "for (int64_t __k%d = __base%d; __k%d < __end%d; __k%d++) { __out%d->elems[__k%d] = ",
                            lid, lid, lid, lid, lid, lid, lid);
                    {
                        char jb[128];
                        snprintf(jb, sizeof jb, "__jobs%d[__k%d]", lid, lid);
                        em_emit_conc_result_expr(jb, ret, s->conc_kind, NULL, 0);
                    }
                    fputs("; ", g_em->out);
                    if (em_is_owned_type(ret)) {
                        char eb[128];
                        snprintf(eb, sizeof eb, "__out%d->elems[__k%d]", lid, lid);
                        char *rc = em_retain_call(ret, eb);
                        if (rc) { fprintf(g_em->out, "%s; ", rc); free(rc); }
                    }
                    fprintf(g_em->out, "ro_job_release(__jobs%d[__k%d]); } } ", lid, lid);
                    fprintf(g_em->out, "free(__jobs%d); __out%d; });\n", lid, lid);
                    em_var_declare_mut(s->conc_result, arrtype, 1);
                    { char vb[512]; snprintf(vb, sizeof vb, "v_%s", s->conc_result); em_owned_add_force(vb, arrtype, 1); }
                    free(intype);
                    free(arrtype);
                    free(osname);
                    break;
                }
                default:
                    fputs("/* conc op */\n", g_em->out);
                    break;
            }
            return;
        }
        case ST_TIME_OP: {
            em_ind(g_em->indent);
            switch (s->time_op) {
                case TMOP_NOW: case TMOP_MONOTONIC: case TMOP_PERF:
                case TMOP_PROCESS: case TMOP_THREAD: {
                    const char *cid = s->time_op == TMOP_NOW ? "CLOCK_REALTIME" :
                                      s->time_op == TMOP_MONOTONIC ? "CLOCK_MONOTONIC" :
                                      s->time_op == TMOP_PERF ? "CLOCK_MONOTONIC_RAW" :
                                      s->time_op == TMOP_PROCESS ? "CLOCK_PROCESS_CPUTIME_ID" :
                                      "CLOCK_THREAD_CPUTIME_ID";
                    fprintf(g_em->out, "double v_%s = ro_time_clock_double(%s);\n", s->name, cid);
                    em_var_declare_mut(s->name, "f64", 1);
                    break;
                }
                case TMOP_NOW_NS: case TMOP_MONOTONIC_NS: case TMOP_PERF_NS:
                case TMOP_PROCESS_NS: case TMOP_THREAD_NS: {
                    const char *cid = s->time_op == TMOP_NOW_NS ? "CLOCK_REALTIME" :
                                      s->time_op == TMOP_MONOTONIC_NS ? "CLOCK_MONOTONIC" :
                                      s->time_op == TMOP_PERF_NS ? "CLOCK_MONOTONIC_RAW" :
                                      s->time_op == TMOP_PROCESS_NS ? "CLOCK_PROCESS_CPUTIME_ID" :
                                      "CLOCK_THREAD_CPUTIME_ID";
                    fprintf(g_em->out, "int64_t v_%s = ro_time_clock_ns(%s);\n", s->name, cid);
                    em_var_declare_mut(s->name, "i64", 1);
                    break;
                }
                case TMOP_FORMAT: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_time_format((", s->name);
                    em_expr(s->expr, "string");
                    fputs("), (double)(", g_em->out);
                    if (s->expr2) em_expr(s->expr2, "f64");
                    else fputs("0.0", g_em->out);
                    fprintf(g_em->out, "), %d, %d);\n", s->esp_arg, s->expr2 ? 0 : 1);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case TMOP_PARSE: {
                    fprintf(g_em->out, "double v_%s = ro_time_parse((", s->name);
                    em_expr(s->expr, "string");
                    fputs("), (", g_em->out);
                    em_expr(s->expr2, "string");
                    fprintf(g_em->out, "), %d);\n", s->esp_arg);
                    em_var_declare_mut(s->name, "f64", 1);
                    break;
                }
                case TMOP_READABLE: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_time_readable((double)(", s->name);
                    if (s->expr2) em_expr(s->expr2, "f64");
                    else fputs("0.0", g_em->out);
                    fprintf(g_em->out, "), %d, %d);\n", s->esp_arg, s->expr2 ? 0 : 1);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case TMOP_PART: {
                    if (s->esp_arg == TMPART_DAYLIGHT) {
                        fprintf(g_em->out, "_Bool v_%s = ro_time_part((double)(", s->name);
                        em_expr(s->expr, "f64");
                        fprintf(g_em->out, "), %d, %d) != 0;\n", s->esp_arg, s->conc_has_timeout);
                        em_var_declare_mut(s->name, "bool", 1);
                    } else {
                        fprintf(g_em->out, "int64_t v_%s = ro_time_part((double)(", s->name);
                        em_expr(s->expr, "f64");
                        fprintf(g_em->out, "), %d, %d);\n", s->esp_arg, s->conc_has_timeout);
                        em_var_declare_mut(s->name, "i64", 1);
                    }
                    break;
                }
                case TMOP_TZ_OFFSET: {
                    fprintf(g_em->out, "int64_t v_%s = (int64_t)timezone;\n", s->name);
                    em_var_declare_mut(s->name, "i64", 1);
                    break;
                }
                case TMOP_ALTZONE: {
                    fprintf(g_em->out, "int64_t v_%s = ro_time_altzone();\n", s->name);
                    em_var_declare_mut(s->name, "i64", 1);
                    break;
                }
                case TMOP_DAYLIGHT: {
                    fprintf(g_em->out, "_Bool v_%s = daylight != 0;\n", s->name);
                    em_var_declare_mut(s->name, "bool", 1);
                    break;
                }
                default:
                    fputs("/* time op */\n", g_em->out);
                    break;
            }
            return;
        }
        case ST_REQUEST_OP: {
            char vb[512];
            snprintf(vb, sizeof vb, "v_%s", s->name);
            em_ind(g_em->indent);
            fprintf(g_em->out, "void* v_%s = ro_req_perform(\"%s\", (", s->name, s->req_method);
            em_expr(s->expr, "string");
            fputs("), (", g_em->out);
            int json_body = 0;
            if (!s->req_body) {
                fputs("NULL", g_em->out);
            } else if (s->req_body_kind == 2) {
                json_body = 1;
                char *bt2 = em_infer_type(s->req_body);
                if (bt2 && strcmp(bt2, "string") == 0) {
                    em_expr(s->req_body, "string");
                } else {
                    int jid = em_tmp();
                    fprintf(g_em->out, "({ RoJson *__jt%d = (", jid);
                    em_emit_json_tree_of(s->req_body);
                    fprintf(g_em->out, "); char *__js%d = ro_json_serialize(__jt%d, 0); ro_json_release(__jt%d); __js%d; })",
                            jid, jid, jid, jid);
                }
                free(bt2);
            } else {
                em_expr(s->req_body, "string");
            }
            fprintf(g_em->out, "), %d, (", json_body);
            if (s->req_timeout) em_expr(s->req_timeout, "i64");
            else fputs("0", g_em->out);
            fputs("), 0, ", g_em->out);   /* session = 0 (one-shot) */
            if (s->req_hdr_count > 0) {
                fprintf(g_em->out, "%d, (const char *const[]){", s->req_hdr_count);
                for (int i = 0; i < s->req_hdr_count; i++) {
                    if (i) fputs(", ", g_em->out);
                    em_expr(s->req_hdr_names[i], "string");
                }
                fputs("}, (const char *const[]){", g_em->out);
                for (int i = 0; i < s->req_hdr_count; i++) {
                    if (i) fputs(", ", g_em->out);
                    em_expr(s->req_hdr_vals[i], "string");
                }
                fputc('}', g_em->out);
            } else {
                fputs("0, NULL, NULL", g_em->out);
            }
            if (s->req_par_count > 0) {
                fprintf(g_em->out, ", %d, (const char *const[]){", s->req_par_count);
                for (int i = 0; i < s->req_par_count; i++) {
                    if (i) fputs(", ", g_em->out);
                    em_expr(s->req_par_names[i], "string");
                }
                fputs("}, (const char *const[]){", g_em->out);
                for (int i = 0; i < s->req_par_count; i++) {
                    if (i) fputs(", ", g_em->out);
                    em_expr(s->req_par_vals[i], "string");
                }
                fputc('}', g_em->out);
            } else {
                fputs(", 0, NULL, NULL", g_em->out);
            }
            fputs(");\n", g_em->out);
            em_var_declare_mut(s->name, "response", 1);
            em_owned_add_force(vb, "response", 1);
            return;
        }
        case ST_JSON_OP: {
            em_ind(g_em->indent);
            switch (s->json_op) {
                case JSON_TO: case JSON_TO_PRETTY: {
                    /* Direct serialize for scalar arrays: building a
                     * RoJson tree first (one malloc per element) then
                     * walking it dominated `to json arr` in loops.
                     * Pretty printing and non-scalar elements keep the
                     * generic tree path. */
                    if (s->json_op == JSON_TO) {
                        char *et = em_infer_type(s->expr);
                        if (et && em_is_array_type(et)) {
                            char *inner = ct_inner_type(et);
                            int sint = inner && ct_is_int_type(inner) && inner[0] != 'u';
                            int uint_ = inner && ct_is_int_type(inner) && inner[0] == 'u';
                            int flt = inner && ct_is_float_type(inner);
                            int boo = inner && strcmp(inner, "bool") == 0;
                            int str_ = inner && strcmp(inner, "string") == 0;
                            if (sint || uint_ || flt || boo || str_) {
                                int id = em_tmp();
                                char vb[512];
                                char elem[512];
                                snprintf(vb, sizeof vb, "v_%s", s->name);
                                if (sint)
                                    snprintf(elem, sizeof elem, "{ int64_t __v%d = (int64_t)__a%d->elems[__i%d]; ro_fmt_i64(&__jb%d, &__v%d); } ", id, id, id, id, id);
                                else if (uint_)
                                    snprintf(elem, sizeof elem, "{ uint64_t __v%d = (uint64_t)__a%d->elems[__i%d]; ro_fmt_u64(&__jb%d, &__v%d); } ", id, id, id, id, id);
                                else if (flt)
                                    snprintf(elem, sizeof elem, "ro_json_format_double(__eb%d, sizeof __eb%d, (double)__a%d->elems[__i%d]); sb_puts(&__jb%d, __eb%d); ", id, id, id, id, id, id);
                                else if (boo)
                                    snprintf(elem, sizeof elem, "sb_puts(&__jb%d, __a%d->elems[__i%d] ? \"true\" : \"false\"); ", id, id, id);
                                else
                                    snprintf(elem, sizeof elem, "ro_json_escape_into(&__jb%d, __a%d->elems[__i%d] ? __a%d->elems[__i%d] : \"\"); ", id, id, id, id, id);
                                em_emit_struct_for(et);
                                fprintf(g_em->out, "char* v_%s = ({ struct %s *__a%d = (", s->name, em_array_struct_name(et), id);
                                em_expr(s->expr, et);
                                fprintf(g_em->out, "); StrBuf __jb%d = {0}; { int64_t __rc%d = __a%d->count * 8 + 16; if (__rc%d > 64) { __jb%d.buf = xmalloc((size_t)__rc%d); __jb%d.cap = (size_t)__rc%d; } } sb_putc(&__jb%d, '['); for (int64_t __i%d = 0; __i%d < __a%d->count; __i%d++) { char __eb%d[64]; if (__i%d) sb_putc(&__jb%d, ','); %s} sb_putc(&__jb%d, ']'); ",
                                        id, id, id, id, id, id, id, id, id, id, id, id, id, id, id, id, elem, id);
                                if (em_is_owned_type(et) && em_produces_owned(s->expr)) {
                                    char ab[64];
                                    snprintf(ab, sizeof ab, "__a%d", id);
                                    char *rel = em_release_call(et, ab);
                                    if (rel) { fprintf(g_em->out, "%s; ", rel); free(rel); }
                                }
                                fprintf(g_em->out, "ro_str_box_take(__jb%d.buf ? __jb%d.buf : xstrdup2(\"[]\")); });\n", id, id);
                                em_var_declare_mut(s->name, "string", 1);
                                em_owned_add_force(vb, "string", 1);
                                free(inner);
                                free(et);
                                break;
                            }
                            free(inner);
                        }
                        free(et);
                    }
                    int id = em_tmp();
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ({ RoJson *__jt%d = (", s->name, id);
                    em_emit_json_tree_of(s->expr);
                    fprintf(g_em->out, "); char *__js%d = ro_json_serialize(__jt%d, %d); ro_json_release(__jt%d); ro_str_box_take(__js%d); });\n",
                            id, id, s->json_op == JSON_TO_PRETTY ? 1 : 0, id, id);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case JSON_FROM: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "void* v_%s = ro_json_parse((", s->name);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "json", 1);
                    em_owned_add_force(vb, "json", 1);
                    break;
                }
                case JSON_READ_FILE: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "void* v_%s = ro_json_parse(ro_json_read_file((", s->name);
                    em_expr(s->expr, "string");
                    fputs(")));\n", g_em->out);
                    em_var_declare_mut(s->name, "json", 1);
                    em_owned_add_force(vb, "json", 1);
                    break;
                }
                case JSON_WRITE_FILE: {
                    int id = em_tmp();
                    fprintf(g_em->out, "({ char *__jp%d = (", id);
                    em_expr(s->expr, "string");
                    fprintf(g_em->out, "); RoJson *__jt%d = (", id);
                    em_emit_json_tree_of(s->expr2);
                    fprintf(g_em->out, "); char *__js%d = ro_json_serialize(__jt%d, 0); ro_json_write_file(__jp%d, __js%d); ro_json_release(__jt%d); free(__js%d); });\n",
                            id, id, id, id, id, id);
                    break;
                }
                default:
                    fputs("/* json op */\n", g_em->out);
                    break;
            }
            return;
        }
        case ST_HASH_OP: {
            em_ind(g_em->indent);
            switch (s->hash_op) {
                case HASH_ONESHOT: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fputs("char* v_", g_em->out);
                    fprintf(g_em->out, "%s = ro_hash_oneshot((", s->name);
                    em_expr(s->expr, "string");
                    fputs("), (", g_em->out);
                    em_expr(s->expr2, "string");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case HASH_FILE: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fputs("char* v_", g_em->out);
                    fprintf(g_em->out, "%s = ro_hash_file((", s->name);
                    em_expr(s->expr, "string");
                    fputs("), (", g_em->out);
                    em_expr(s->expr2, "string");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case HASH_START: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "void* v_%s = ro_hash_new((", s->name);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "hasher", 1);
                    em_owned_add_force(vb, "hasher", 1);
                    break;
                }
                case HASH_ADD: {
                    int id = em_tmp();
                    fprintf(g_em->out, "({ char *__ht%d = (", id);
                    em_expr(s->expr, "string");
                    fprintf(g_em->out, "); ro_hash_update((RoHash*)v_%s, __ht%d, strlen(__ht%d)); });\n",
                            s->name, id, id);
                    break;
                }
                case HASH_HEX: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_hash_hex((RoHash*)v_%s);\n", s->name, s->target->name);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case HASH_DIGEST: {
                    int id = em_tmp();
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    em_emit_struct_for("[i64]");
                    fprintf(g_em->out, "struct Arr_i64* v_%s;\n", s->name);
                    em_var_declare_mut(s->name, "[i64]", 1);
                    em_owned_add_force(vb, "[i64]", 1);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "{ int64_t __dn%d = 0; unsigned char *__db%d = ro_hash_digest((RoHash*)v_%s, &__dn%d); ", id, id, s->target->name, id);
                    fprintf(g_em->out, "v_%s = xmalloc(sizeof(struct Arr_i64)); v_%s->count = __dn%d; v_%s->cap = __dn%d; v_%s->refcount = 1; ", s->name, s->name, id, s->name, id, s->name);
                    fprintf(g_em->out, "v_%s->elems = xmalloc(sizeof(int64_t) * (size_t)(__dn%d > 0 ? __dn%d : 1)); ", s->name, id, id);
                    fprintf(g_em->out, "for (int64_t __dk%d = 0; __dk%d < __dn%d; __dk%d++) v_%s->elems[__dk%d] = (int64_t)__db%d[__dk%d]; free(__db%d); }\n",
                            id, id, id, id, s->name, id, id, id, id);
                    break;
                }
                case HASH_COPY: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "void* v_%s = ro_hash_copy((RoHash*)v_%s);\n", s->name, s->target->name);
                    em_var_declare_mut(s->name, "hasher", 1);
                    em_owned_add_force(vb, "hasher", 1);
                    break;
                }
                case HASH_DERIVE_KEY: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fputs("char* v_", g_em->out);
                    fprintf(g_em->out, "%s = ro_hash_pbkdf2((", s->name);
                    em_expr(s->expr, "string");
                    fputs("), (", g_em->out);
                    em_expr(s->expr2, "string");
                    fputs("), (int64_t)(", g_em->out);
                    em_expr(s->expr3, "i64");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case HASH_DERIVE_SCRYPT: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fputs("char* v_", g_em->out);
                    fprintf(g_em->out, "%s = ro_hash_scrypt((", s->name);
                    em_expr(s->expr, "string");
                    fputs("), (", g_em->out);
                    em_expr(s->expr2, "string");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                default:
                    fputs("/* hash op */\n", g_em->out);
                    break;
            }
            return;
        }
        case ST_AI_OP: {
            em_ind(g_em->indent);
            switch (s->ai_op) {
                case AI_MODEL:
                    fputs("ro_ai_set_model((", g_em->out);
                    em_expr(s->expr, "string");
                    if (s->expr2) {
                        fputs("), (", g_em->out);
                        em_expr(s->expr2, "string");
                        fputs(")", g_em->out);
                    } else {
                        fputs("), NULL", g_em->out);
                    }
                    fputs(");\n", g_em->out);
                    break;
                case AI_EMBED_MODEL:
                    fputs("ro_ai_set_embed_model((", g_em->out);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    break;
                case AI_SET_SYSTEM:
                    fputs("ro_ai_set_system((", g_em->out);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    break;
                case AI_FORGET:
                    fputs("ro_ai_forget();\n", g_em->out);
                    break;
                case AI_ASK:
                case AI_STREAM: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_ai_chat((", s->name);
                    em_expr(s->expr, "string");
                    fprintf(g_em->out, "), %d);\n", s->ai_op == AI_STREAM ? 1 : 0);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case AI_EMBED: {
                    int id = em_tmp();
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    em_emit_struct_for("[f64]");
                    fprintf(g_em->out, "struct Arr_f64* v_%s;\n", s->name);
                    em_var_declare_mut(s->name, "[f64]", 1);
                    em_owned_add_force(vb, "[f64]", 1);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "{ int64_t __an%d = 0; double *__av%d = ro_ai_embed((", id, id);
                    em_expr(s->expr, "string");
                    fprintf(g_em->out, "), &__an%d); ", id);
                    fprintf(g_em->out, "v_%s = xmalloc(sizeof(struct Arr_f64)); ", s->name);
                    fprintf(g_em->out, "v_%s->count = __an%d; v_%s->cap = __an%d; v_%s->refcount = 1; ", s->name, id, s->name, id, s->name);
                    fprintf(g_em->out, "v_%s->elems = xmalloc(sizeof(double) * (size_t)(__an%d > 0 ? __an%d : 1)); ", s->name, id, id);
                    fprintf(g_em->out, "for (int64_t __ak%d = 0; __ak%d < __an%d; __ak%d++) v_%s->elems[__ak%d] = __av%d[__ak%d]; free(__av%d); }\n",
                            id, id, id, id, s->name, id, id, id, id);
                    break;
                }
                case AI_SIMILARITY: {
                    int id = em_tmp();
                    em_emit_struct_for("[f64]");
                    fprintf(g_em->out, "double v_%s = ({ struct Arr_f64 *__aa%d = (", s->name, id);
                    em_expr(s->expr, "[f64]");
                    fprintf(g_em->out, "); struct Arr_f64 *__ab%d = (", id);
                    em_expr(s->expr2, "[f64]");
                    fprintf(g_em->out, "); ro_ai_cosine(__aa%d->elems, __aa%d->count, __ab%d->elems, __ab%d->count); });\n",
                            id, id, id, id);
                    em_var_declare_mut(s->name, "f64", 1);
                    break;
                }
                case AI_STATUS: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_str_box(ro_ai_status_str());\n", s->name);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                default:
                    fputs("/* ai op */\n", g_em->out);
                    break;
            }
            return;
        }
        case ST_DATA_OP: {
            char vb[512];
            snprintf(vb, sizeof vb, "v_%s", s->name ? s->name : "");
            em_ind(g_em->indent);
            switch (s->data_op) {
                case DATA_LOAD_CSV: case DATA_LOAD_TSV: case DATA_LOAD_JSON: case DATA_LOAD_TABLE: {
                    int fmt = s->data_op == DATA_LOAD_CSV ? 0 : s->data_op == DATA_LOAD_TSV ? 1 :
                              s->data_op == DATA_LOAD_JSON ? 2 : 3;
                    fprintf(g_em->out, "RoData* v_%s = ro_data_load_file(", s->name);
                    em_c_string(s->data_path);
                    fprintf(g_em->out, ", %d);\n", fmt);
                    em_data_declare_table(s);
                    break;
                }
                case DATA_MAKE_TABLE:
                    fprintf(g_em->out, "RoData* v_%s = ro_data_make_table(", s->name);
                    em_c_string(s->data_title);
                    fputs(", ", g_em->out);
                    em_data_str_array(s->data_strs, s->data_str_count);
                    fprintf(g_em->out, ", %d);\n", s->data_str_count);
                    em_data_declare_table(s);
                    break;
                case DATA_ADD_ROW: {
                    int id = em_tmp();
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "{ char *__dc%d[] = { ", id);
                    for (int i = 0; i < s->data_expr_count; i++) {
                        if (i) fputs(", ", g_em->out);
                        em_data_text_cell(s->data_exprs[i]);
                    }
                    fprintf(g_em->out, "}; ro_data_add_row(v_%s, \"%s\", __dc%d, %d); }\n",
                            s->data_table, s->data_table, id, s->data_expr_count);
                    break;
                }
                case DATA_ADD_COLUMN: {
                    int id = em_tmp();
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "{ char *__dc%d[] = { ", id);
                    for (int i = 0; i < s->data_expr_count; i++) {
                        if (i) fputs(", ", g_em->out);
                        em_data_text_cell(s->data_exprs[i]);
                    }
                    fprintf(g_em->out, "}; ro_data_add_column_values(v_%s, \"%s\", ", s->data_table, s->data_table);
                    em_c_string(s->data_col);
                    fprintf(g_em->out, ", __dc%d, %d); }\n", id, s->data_expr_count);
                    break;
                }
                case DATA_MAKE_COLUMN: case DATA_CHANGE_COLUMN:
                    em_data_loop(s, 1);
                    break;
                case DATA_RENAME_COLUMN:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_data_rename_col(v_%s, \"%s\", ", s->data_table, s->data_table);
                    em_c_string(s->data_col);
                    fputs(", ", g_em->out);
                    em_c_string(s->data_col2);
                    fputs(");\n", g_em->out);
                    break;
                case DATA_DROP_COLUMN:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_data_drop_col(v_%s, ", s->data_table);
                    em_c_string(s->data_col);
                    fputs(");\n", g_em->out);
                    break;
                case DATA_KEEP_WHERE:
                    fprintf(g_em->out, "RoData* v_%s;\n", s->name);
                    em_data_declare_table(s);
                    em_ind(g_em->indent);
                    em_data_loop(s, 0);
                    break;
                case DATA_SORT_BY:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "RoData* v_%s = ro_data_box_new(ro_data_sort(v_%s->tab, ", s->name, s->data_table);
                    em_c_string(s->data_col);
                    fprintf(g_em->out, ", %d));\n", s->esp_arg == 1 ? 1 : 0);
                    em_data_declare_table(s);
                    break;
                case DATA_PICK_COLUMNS:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "RoData* v_%s = ro_data_box_new(ro_data_pick(v_%s->tab, ", s->name, s->data_table);
                    em_data_str_array(s->data_strs, s->data_str_count);
                    fprintf(g_em->out, ", %d));\n", s->data_str_count);
                    em_data_declare_table(s);
                    break;
                case DATA_FIRST_ROWS: case DATA_HEAD_ROWS:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "RoData* v_%s = ro_data_box_new(ro_data_first(v_%s->tab, %d));\n",
                            s->name, s->data_table, s->data_op == DATA_HEAD_ROWS ? 5 : s->esp_arg);
                    em_data_declare_table(s);
                    break;
                case DATA_REMOVE_DUPLICATES:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "RoData* v_%s = ro_data_box_new(ro_data_dedup(v_%s->tab));\n", s->name, s->data_table);
                    em_data_declare_table(s);
                    break;
                case DATA_SUMMARIZE: {
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "RoData* v_%s = ro_data_box_new(ro_data_summarize(v_%s->tab, ", s->name, s->data_table);
                    em_c_string(s->data_col);
                    fputs(", ", g_em->out);
                    em_data_str_array(s->data_strs, s->data_str_count);
                    fputs(", (int[]){", g_em->out);
                    for (int i = 0; i < s->data_int_count; i++) {
                        if (i) fputs(", ", g_em->out);
                        fprintf(g_em->out, "%d", s->data_ints[i]);
                    }
                    fprintf(g_em->out, "}, %d));\n", s->data_int_count);
                    em_data_declare_table(s);
                    break;
                }
                case DATA_AGG_AVERAGE: case DATA_AGG_TOTAL: case DATA_AGG_MINIMUM:
                case DATA_AGG_MAXIMUM: case DATA_AGG_MEDIAN: {
                    int agg = s->data_op == DATA_AGG_AVERAGE ? DAGG_AVERAGE :
                              s->data_op == DATA_AGG_TOTAL ? DAGG_TOTAL :
                              s->data_op == DATA_AGG_MINIMUM ? DAGG_MINIMUM :
                              s->data_op == DATA_AGG_MAXIMUM ? DAGG_MAXIMUM : DAGG_MEDIAN;
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "double v_%s = ro_data_agg1(v_%s, ", s->name, s->data_table);
                    em_c_string(s->data_col);
                    fprintf(g_em->out, ", %d);\n", agg);
                    em_var_declare_mut(s->name, "f64", 1);
                    break;
                }
                case DATA_AGG_STDDEV:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "double v_%s = ro_data_stddev(v_%s, ", s->name, s->data_table);
                    em_c_string(s->data_col);
                    fputs(");\n", g_em->out);
                    em_var_declare_mut(s->name, "f64", 1);
                    break;
                case DATA_QUANTILE:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "double v_%s = ro_data_quantile(v_%s, ", s->name, s->data_table);
                    em_c_string(s->data_col);
                    fputs(", (double)(", g_em->out);
                    em_expr(s->expr, "f64");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "f64", 1);
                    break;
                case DATA_COUNT_ROWS: case DATA_COUNT_COLS:
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "int64_t v_%s = %s(v_%s);\n", s->name,
                            s->data_op == DATA_COUNT_ROWS ? "ro_data_rows" : "ro_data_cols", s->data_table);
                    em_var_declare_mut(s->name, "i64", 1);
                    break;
                case DATA_COLUMNS_OF: case DATA_COLUMN_VALUES: {
                    int id = em_tmp();
                    em_data_check_table(s);
                    em_emit_struct_for("[string]");
                    fprintf(g_em->out, "struct Arr_string* v_%s;\n", s->name);
                    em_var_declare_mut(s->name, "[string]", 1);
                    em_owned_add_force(vb, "[string]", 1);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "{ int64_t __dn%d = 0; char **__dv%d = ", id, id);
                    if (s->data_op == DATA_COLUMNS_OF) {
                        fprintf(g_em->out, "ro_data_columns_list(v_%s, &__dn%d); ", s->data_table, id);
                    } else {
                        fprintf(g_em->out, "ro_data_column_strings(v_%s, ", s->data_table);
                        em_c_string(s->data_col);
                        fprintf(g_em->out, ", &__dn%d); ", id);
                    }
                    fprintf(g_em->out, "v_%s = xmalloc(sizeof(struct Arr_string)); ", s->name);
                    fprintf(g_em->out, "v_%s->count = __dn%d; v_%s->cap = __dn%d; v_%s->refcount = 1; ", s->name, id, s->name, id, s->name);
                    fprintf(g_em->out, "v_%s->elems = xmalloc(sizeof(char*) * (size_t)(__dn%d > 0 ? __dn%d : 1)); ", s->name, id, id);
                    fprintf(g_em->out, "for (int64_t __dk%d = 0; __dk%d < __dn%d; __dk%d++) { ", id, id, id, id);
                    fprintf(g_em->out, "v_%s->elems[__dk%d] = ro_str_box(__dv%d[__dk%d]); free(__dv%d[__dk%d]); } ", s->name, id, id, id, id, id);
                    fprintf(g_em->out, "free(__dv%d); }\n", id);
                    break;
                }
                case DATA_NUMBERS_OF: {
                    int id = em_tmp();
                    em_data_check_table(s);
                    em_emit_struct_for("[f64]");
                    fprintf(g_em->out, "struct Arr_f64* v_%s;\n", s->name);
                    em_var_declare_mut(s->name, "[f64]", 1);
                    em_owned_add_force(vb, "[f64]", 1);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "{ int64_t __dn%d = 0; double *__dv%d = ro_data_numbers(v_%s, ", id, id, s->data_table);
                    em_c_string(s->data_col);
                    fprintf(g_em->out, ", &__dn%d); ", id);
                    fprintf(g_em->out, "v_%s = xmalloc(sizeof(struct Arr_f64)); ", s->name);
                    fprintf(g_em->out, "v_%s->count = __dn%d; v_%s->cap = __dn%d; v_%s->refcount = 1; ", s->name, id, s->name, id, s->name);
                    fprintf(g_em->out, "v_%s->elems = xmalloc(sizeof(double) * (size_t)(__dn%d > 0 ? __dn%d : 1)); ", s->name, id, id);
                    fprintf(g_em->out, "for (int64_t __dk%d = 0; __dk%d < __dn%d; __dk%d++) v_%s->elems[__dk%d] = __dv%d[__dk%d]; free(__dv%d); }\n",
                            id, id, id, id, s->name, id, id, id, id);
                    break;
                }
                case DATA_VALUE_AT:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "char* v_%s = ro_str_box(ro_data_value_at(v_%s, \"%s\", (int64_t)(", s->name, s->data_table, s->data_table);
                    em_expr(s->expr, "i64");
                    fputs("), ", g_em->out);
                    em_c_string(s->data_col);
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                case DATA_CORRELATION:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "double v_%s = ro_data_correlation(v_%s, ", s->name, s->data_table);
                    em_c_string(s->data_col);
                    fputs(", ", g_em->out);
                    em_c_string(s->data_col2);
                    fputs(");\n", g_em->out);
                    em_var_declare_mut(s->name, "f64", 1);
                    break;
                case DATA_DESCRIBE_COL:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "RoData* v_%s = ro_data_box_new(ro_data_describe_col(v_%s->tab, ", s->name, s->data_table);
                    em_c_string(s->data_col);
                    fputs("));\n", g_em->out);
                    em_data_declare_table(s);
                    break;
                case DATA_DESCRIBE_TABLE:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "RoData* v_%s = ro_data_box_new(ro_data_describe_table(v_%s->tab));\n", s->name, s->data_table);
                    em_data_declare_table(s);
                    break;
                case DATA_SHOW_TABLE:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_data_show_table(v_%s->tab);\n", s->data_table);
                    break;
                case DATA_SHOW_SUMMARY: {
                    int id = em_tmp();
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "{ RoDataTable *__dd%d = ro_data_describe_table(v_%s->tab); ro_data_show_table(__dd%d); ro_data_free_table(__dd%d); }\n",
                            id, s->data_table, id, id);
                    break;
                }
                case DATA_SAVE_TABLE:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_data_save_table(v_%s->tab, ", s->data_table);
                    em_c_string(s->data_path);
                    fputs(");\n", g_em->out);
                    break;
                case DATA_CHART_BAR: case DATA_CHART_LINE: case DATA_CHART_SCATTER:
                case DATA_CHART_PIE: case DATA_CHART_HIST: case DATA_CHART_BOX:
                case DATA_CHART_HEAT: {
                    int rdk = s->data_op == DATA_CHART_BAR ? 0 : s->data_op == DATA_CHART_LINE ? 1 :
                              s->data_op == DATA_CHART_SCATTER ? 2 : s->data_op == DATA_CHART_PIE ? 3 :
                              s->data_op == DATA_CHART_HIST ? 4 : s->data_op == DATA_CHART_BOX ? 5 : 6;
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_data_write_chart(v_%s->tab, %d, ", s->data_table, rdk);
                    if (s->data_col) em_c_string(s->data_col); else fputs("NULL", g_em->out);
                    fputs(", ", g_em->out);
                    if (s->data_col2) em_c_string(s->data_col2); else fputs("NULL", g_em->out);
                    fputs(", ", g_em->out);
                    em_data_str_array(s->data_strs, s->data_str_count);
                    fprintf(g_em->out, ", %d, %d, ", s->data_str_count, s->esp_arg);
                    if (s->data_title) em_c_string(s->data_title); else fputs("NULL", g_em->out);
                    fputs(", ", g_em->out);
                    em_c_string(s->data_path);
                    fputs(");\n", g_em->out);
                    break;
                }
                case DATA_DASHBOARD:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "ro_data_dashboard(v_%s->tab, ", s->data_table);
                    if (s->data_title) em_c_string(s->data_title); else fputs("NULL", g_em->out);
                    fputs(", ", g_em->out);
                    em_c_string(s->data_path);
                    fputs(");\n", g_em->out);
                    break;
                case DATA_FIT_LINE:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "RoData* v_%s = ro_data_fit_line(v_%s, ", s->name, s->data_table);
                    em_c_string(s->data_col);
                    fputs(", ", g_em->out);
                    em_c_string(s->data_col2);
                    fputs(");\n", g_em->out);
                    em_data_declare_table(s);
                    break;
                case DATA_PREDICT:
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "double v_%s = ro_data_predict(v_%s, (double)(", s->name, s->data_table);
                    em_expr(s->expr, "f64");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "f64", 1);
                    break;
                case DATA_TEACH_CLASSIFIER:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "RoData* v_%s = ro_data_teach(v_%s, ", s->name, s->data_table);
                    em_data_str_array(s->data_strs, s->data_str_count);
                    fprintf(g_em->out, ", %d, ", s->data_str_count);
                    em_c_string(s->data_col);
                    fputs(");\n", g_em->out);
                    em_data_declare_table(s);
                    break;
                case DATA_CLASSIFY: {
                    int id = em_tmp();
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "char* v_%s;\n", s->name);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "{ double __dv%d[] = { ", id);
                    for (int i = 0; i < s->data_expr_count; i++) {
                        if (i) fputs(", ", g_em->out);
                        fputs("(double)(", g_em->out);
                        em_expr(s->data_exprs[i], "f64");
                        fputs(")", g_em->out);
                    }
                    fprintf(g_em->out, "}; char *__dg%d = ro_data_classify(v_%s, \"%s\", __dv%d, %d); v_%s = ro_str_box(__dg%d); free(__dg%d); }\n",
                            id, s->data_table, s->data_table, id, s->data_expr_count, s->name, id, id);
                    break;
                }
                case DATA_CLUSTERS:
                    em_data_check_table(s);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "RoData* v_%s = ro_data_box_new(ro_data_kmeans(v_%s->tab, ", s->name, s->data_table);
                    em_data_str_array(s->data_strs, s->data_str_count);
                    fprintf(g_em->out, ", %d, %d));\n", s->data_str_count, s->esp_arg);
                    em_data_declare_table(s);
                    break;
                case DATA_DATA_FILES: {
                    int id = em_tmp();
                    em_emit_struct_for("[string]");
                    fprintf(g_em->out, "struct Arr_string* v_%s;\n", s->name);
                    em_var_declare_mut(s->name, "[string]", 1);
                    em_owned_add_force(vb, "[string]", 1);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "{ int64_t __dn%d = 0; char **__dv%d = ro_data_files(", id, id);
                    em_c_string(s->data_path);
                    fprintf(g_em->out, ", &__dn%d); ", id);
                    fprintf(g_em->out, "v_%s = xmalloc(sizeof(struct Arr_string)); ", s->name);
                    fprintf(g_em->out, "v_%s->count = __dn%d; v_%s->cap = __dn%d; v_%s->refcount = 1; ", s->name, id, s->name, id, s->name);
                    fprintf(g_em->out, "v_%s->elems = xmalloc(sizeof(char*) * (size_t)(__dn%d > 0 ? __dn%d : 1)); ", s->name, id, id);
                    fprintf(g_em->out, "for (int64_t __dk%d = 0; __dk%d < __dn%d; __dk%d++) { ", id, id, id, id);
                    fprintf(g_em->out, "v_%s->elems[__dk%d] = ro_str_box(__dv%d[__dk%d]); free(__dv%d[__dk%d]); } ", s->name, id, id, id, id, id);
                    fprintf(g_em->out, "free(__dv%d); }\n", id);
                    break;
                }
                default:
                    fputs("/* data_file_system op */\n", g_em->out);
                    break;
            }
            return;
        }
        case ST_FILESYS_OP: {
            em_ind(g_em->indent);
            switch (s->fs_op) {
                case FS_CREATE:
                    fputs("ro_fs_open_for((", g_em->out);
                    em_expr(s->expr, "string");
                    fputs("), \"w\", \"create\");\n", g_em->out);
                    break;
                case FS_OPEN:
                    fputs("ro_fs_open_for((", g_em->out);
                    em_expr(s->expr, "string");
                    fputs("), \"a\", \"open\");\n", g_em->out);
                    break;
                case FS_WRITE:
                    fputs("ro_fs_write((", g_em->out);
                    em_expr(s->expr, "string");
                    fputs("), 0);\n", g_em->out);
                    break;
                case FS_WRITE_NL:
                    fputs("ro_fs_write((", g_em->out);
                    em_expr(s->expr, "string");
                    fputs("), 1);\n", g_em->out);
                    break;
                case FS_CLOSE:
                    fputs("ro_fs_close();\n", g_em->out);
                    break;
                case FS_READ_TEXT: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fputs("char* v_", g_em->out);
                    fprintf(g_em->out, "%s = ro_fs_read_all((", s->name);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case FS_LIST: {
                    int id = em_tmp();
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    em_emit_struct_for("[string]");
                    fprintf(g_em->out, "struct Arr_string* v_%s;\n", s->name);
                    em_var_declare_mut(s->name, "[string]", 1);
                    em_owned_add_force(vb, "[string]", 1);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "{ int64_t __fn%d = 0; char **__fi%d = ro_fs_list((", id, id);
                    em_expr(s->expr, "string");
                    fprintf(g_em->out, "), &__fn%d); ", id);
                    fprintf(g_em->out, "v_%s = xmalloc(sizeof(struct Arr_string)); ", s->name);
                    fprintf(g_em->out, "v_%s->count = __fn%d; v_%s->cap = __fn%d; v_%s->refcount = 1; ", s->name, id, s->name, id, s->name);
                    fprintf(g_em->out, "v_%s->elems = xmalloc(sizeof(char*) * (size_t)(__fn%d > 0 ? __fn%d : 1)); ", s->name, id, id);
                    fprintf(g_em->out, "for (int64_t __fk%d = 0; __fk%d < __fn%d; __fk%d++) { ", id, id, id, id);
                    fprintf(g_em->out, "v_%s->elems[__fk%d] = ro_str_box(__fi%d[__fk%d]); free(__fi%d[__fk%d]); } ", s->name, id, id, id, id, id);
                    fprintf(g_em->out, "free(__fi%d); }\n", id);
                    break;
                }
                case FS_CHECK_EXISTS:
                    fprintf(g_em->out, "_Bool v_%s = (_Bool)ro_fs_exists((", s->name);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "bool", 1);
                    break;
                case FS_SIZE:
                    fprintf(g_em->out, "int64_t v_%s = ro_fs_size((", s->name);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    em_var_declare_mut(s->name, "i64", 1);
                    break;
                case FS_CWD: {
                    char vb[512];
                    snprintf(vb, sizeof vb, "v_%s", s->name);
                    fprintf(g_em->out, "char* v_%s = ro_fs_cwd();\n", s->name);
                    em_var_declare_mut(s->name, "string", 1);
                    em_owned_add_force(vb, "string", 1);
                    break;
                }
                case FS_CHDIR:
                    fputs("ro_fs_chdir((", g_em->out);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    break;
                case FS_MKDIR:
                    fputs("ro_fs_mkdir_p((", g_em->out);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    break;
                case FS_RMDIR:
                    fputs("ro_fs_rmdir((", g_em->out);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    break;
                case FS_COPY:
                    fputs("ro_fs_copy((", g_em->out);
                    em_expr(s->expr, "string");
                    fputs("), (", g_em->out);
                    em_expr(s->expr2, "string");
                    fputs("));\n", g_em->out);
                    break;
                case FS_MOVE:
                    fputs("ro_fs_move((", g_em->out);
                    em_expr(s->expr, "string");
                    fputs("), (", g_em->out);
                    em_expr(s->expr2, "string");
                    fputs("));\n", g_em->out);
                    break;
                case FS_DELETE:
                    fputs("ro_fs_delete((", g_em->out);
                    em_expr(s->expr, "string");
                    fputs("));\n", g_em->out);
                    break;
                default:
                    fputs("/* filesys op */\n", g_em->out);
                    break;
            }
            return;
        }
        case ST_SOCKET: {
            int sid = em_tmp();
            char hname[64];
            snprintf(hname, sizeof hname, "ro_sock%d", sid);
            em_ind(g_em->indent);
            if (s->expr) {
                fprintf(g_em->out, "{ char *ro_addr%d = ", sid);
                em_expr(s->expr, "string");
                fputs("; ro_str_retain(ro_addr", g_em->out);
                fprintf(g_em->out, "%d); struct RoSock %s; ro_sock_init(&%s, ro_addr%d", sid, hname, hname, sid);
            } else {
                fprintf(g_em->out, "{ struct RoSock %s; ro_sock_init(&%s, ", hname, hname);
                em_c_string(s->sock_addr ? s->sock_addr : "");
            }
            fprintf(g_em->out, ", %d, %d);\n", s->sock_udp ? 1 : 0, s->sock_server ? 1 : 0);
            if (g_em->sock_depth < 16) {
                g_em->sock_handles[g_em->sock_depth] = xstrdup(hname);
                g_em->sock_ids[g_em->sock_depth] = sid;
                g_em->sock_depth++;
            }
            em_var_push_scope();
            em_stmt(s->body);
            em_var_pop_scope();
            if (g_em->sock_depth > 0) g_em->sock_depth--;
            em_ind(g_em->indent);
            fprintf(g_em->out, "ro_sockend%d: ; ro_sock_cleanup(&%s);", sid, hname);
            if (s->expr) fprintf(g_em->out, " ro_release_str(ro_addr%d);", sid);
            fputs(" }\n", g_em->out);
            return;
        }
        case ST_CONNECT: {
            em_ind(g_em->indent);
            if (g_em->sock_depth > 0)
                fprintf(g_em->out, "ro_sock_connect(&%s);\n", g_em->sock_handles[g_em->sock_depth - 1]);
            return;
        }
        case ST_ACCEPT: {
            em_ind(g_em->indent);
            if (g_em->sock_depth > 0)
                fprintf(g_em->out, "ro_sock_accept(&%s);\n", g_em->sock_handles[g_em->sock_depth - 1]);
            return;
        }
        case ST_SEND: {
            em_ind(g_em->indent);
            if (g_em->sock_depth > 0) {
                fprintf(g_em->out, "ro_sock_send(&%s, ", g_em->sock_handles[g_em->sock_depth - 1]);
                em_expr(s->expr, "string");
                fputs(");\n", g_em->out);
            }
            return;
        }
        case ST_RECEIVE: {
            em_ind(g_em->indent);
            if (g_em->sock_depth > 0) {
                char vb[512];
                snprintf(vb, sizeof vb, "v_%s", s->name);
                fprintf(g_em->out, "char* v_%s = ro_sock_recv(&%s);\n",
                        s->name, g_em->sock_handles[g_em->sock_depth - 1]);
                em_var_declare_mut(s->name, "string", 1);
                em_owned_add_force(vb, "string", 1);
            }
            return;
        }
        case ST_PROBE: {
            em_ind(g_em->indent);
            if (g_em->sock_depth > 0) {
                fprintf(g_em->out, "_Bool v_%s = ro_sock_probe(&%s);\n",
                        s->name, g_em->sock_handles[g_em->sock_depth - 1]);
                em_var_declare_mut(s->name, "bool", 1);
            }
            return;
        }
        case ST_PROBE_ADDR: {
            em_ind(g_em->indent);
            fprintf(g_em->out, "_Bool v_%s = ro_sock_probe_addr(", s->name);
            em_expr(s->expr, "string");
            fputs(", 1000);\n", g_em->out);
            em_var_declare_mut(s->name, "bool", 1);
            return;
        }
        case ST_ASK: {
            em_ind(g_em->indent);
            if (g_em->sock_depth > 0) {
                fprintf(g_em->out, "ro_sock_send(&%s, ", g_em->sock_handles[g_em->sock_depth - 1]);
                em_expr(s->expr, "string");
                fputs(");\n", g_em->out);
                em_ind(g_em->indent);
                char vb[512];
                snprintf(vb, sizeof vb, "v_%s", s->name);
                fprintf(g_em->out, "char* v_%s = ro_sock_recv(&%s);\n",
                        s->name, g_em->sock_handles[g_em->sock_depth - 1]);
                em_var_declare_mut(s->name, "string", 1);
                em_owned_add_force(vb, "string", 1);
            }
            return;
        }
        case ST_SCAN: {
            em_emit_struct_for("[i64]");
            int id = em_tmp();
            em_ind(g_em->indent);
            fprintf(g_em->out, "struct Arr_i64 *__sa%d = xmalloc(sizeof(struct Arr_i64));\n", id);
            em_ind(g_em->indent);
            fprintf(g_em->out, "__sa%d->count = 0; __sa%d->cap = 0; __sa%d->refcount = 1; __sa%d->elems = xmalloc(sizeof(int64_t));\n", id, id, id, id);
            em_ind(g_em->indent);
            fprintf(g_em->out, "struct Arr_i64* v_%s = __sa%d;\n", s->name, id);
            em_ind(g_em->indent);
            fprintf(g_em->out, "char *ro_shost%d = ", id);
            em_expr(s->expr, "string");
            fputs(";\n", g_em->out);
            em_ind(g_em->indent);
            fprintf(g_em->out, "int64_t __slo%d = ", id);
            em_expr(s->range_start, "i64");
            fputs(";\n", g_em->out);
            em_ind(g_em->indent);
            fprintf(g_em->out, "int64_t __shi%d = ", id);
            em_expr(s->range_end, "i64");
            fputs(";\n", g_em->out);
            em_ind(g_em->indent);
            fprintf(g_em->out, "int64_t __slast%d = __shi%d - %d;\n", id, id, s->inclusive ? 0 : 1);
            em_ind(g_em->indent);
            fprintf(g_em->out, "for (int64_t __sp%d = __slo%d; __sp%d <= __slast%d; __sp%d++) {\n", id, id, id, id, id);
            em_ind(g_em->indent + 1);
            fprintf(g_em->out, "char __saddr%d[512]; snprintf(__saddr%d, sizeof __saddr%d, \"%%s:%%lld\", ro_shost%d, (long long)__sp%d);\n", id, id, id, id, id);
            em_ind(g_em->indent + 1);
            fprintf(g_em->out, "if (ro_sock_probe_addr(__saddr%d, 200)) { int64_t __sv%d = __sp%d; ro_arr_push((void**)&v_%s->elems, &v_%s->count, &v_%s->cap, sizeof(int64_t), &__sv%d); }\n", id, id, id, s->name, s->name, s->name, id);
            em_ind(g_em->indent + 1);
            fprintf(g_em->out, "if (__sp%d == __slast%d) break; }\n", id, id);
            em_var_declare_mut(s->name, "[i64]", 1);
            { char vb[512]; snprintf(vb, sizeof vb, "v_%s", s->name); em_owned_add_force(vb, "[i64]", 1); }
            return;
        }
        case ST_RUN_CMD: {
            Expr *call = xmalloc(sizeof(Expr));
            memset(call, 0, sizeof *call);
            call->kind = EX_CALL;
            call->name = "ex_cmd";
            call->line = s->line;
            call->args = xmalloc(sizeof(Expr *));
            call->args[0] = s->expr;
            call->argc = 1;
            em_ind(g_em->indent);
            em_expr(call, "i64");
            fputs(";\n", g_em->out);
            free(call->args);
            free(call);
            return;
        }
        case ST_TIMEOUT: {
            em_ind(g_em->indent);
            if (g_em->sock_depth > 0) {
                fprintf(g_em->out, "ro_sock_set_timeout(&%s, ", g_em->sock_handles[g_em->sock_depth - 1]);
                em_expr(s->expr, "i64");
                fputs(");\n", g_em->out);
            }
            return;
        }
        case ST_SOCK_CLOSE: {
            em_ind(g_em->indent);
            if (g_em->sock_depth > 0) {
                fprintf(g_em->out, "ro_sock_close_now(&%s); goto ro_sockend%d;\n",
                        g_em->sock_handles[g_em->sock_depth - 1],
                        g_em->sock_ids[g_em->sock_depth - 1]);
            }
            return;
        }
        case ST_CLOSE: {
            em_ind(g_em->indent);
            if (g_em->gui_depth > 0)
                fprintf(g_em->out, "ro_gui_request_close(%s);\n",
                        g_em->gui_handles[g_em->gui_depth - 1]);
            else
                fputs("/* close; outside a gui button */\n", g_em->out);
            return;
        }
        case ST_GUI: {
            int gid = em_tmp();
            int nw = s->gui_widget_count;
            char pfx[64], hname[64];
            snprintf(pfx, sizeof pfx, "ro_gw%d_", gid);
            snprintf(hname, sizeof hname, "ro_gwin%d", gid);
            {
                FILE *prev = em_switch(g_em->f_types);
                fprintf(g_em->out, "static const char %stitle[] = ", pfx);
                em_c_string(s->gui_title ? s->gui_title : "");
                fputs(";\n", g_em->out);
                fputs("static const char *", g_em->out);
                fprintf(g_em->out, "%stexts[] = {", pfx);
                for (int wi = 0; wi < nw; wi++) {
                    if (wi) fputs(", ", g_em->out);
                    em_c_string(s->gui_widgets[wi].text ? s->gui_widgets[wi].text : "");
                }
                if (nw == 0) fputs("\"\"", g_em->out);
                fputs("};\n", g_em->out);
                g_em->out = prev;
            }
            int saved_indent = g_em->indent;
            em_ind(g_em->indent);
            fputs("{\n", g_em->out);
            g_em->indent++;
            em_var_push_scope();
            for (int wi = 0; wi < nw; wi++) {
                GuiWidget *w = &s->gui_widgets[wi];
                if (!w->var_name) continue;
                if (w->kind == 'c') {
                    em_var_declare_mut(w->var_name, "bool", 1);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "_Bool v_%s = %d;\n", w->var_name, w->checked ? 1 : 0);
                } else {
                    em_var_declare_mut(w->var_name, "string", 1);
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "char* v_%s = ro_str_box(", w->var_name);
                    if (w->kind == 'e') em_c_string(w->deflt ? w->deflt : "");
                    else em_c_string(w->text ? w->text : "");
                    fputs(");\n", g_em->out);
                }
            }
            em_ind(g_em->indent);
            fprintf(g_em->out, "struct RoGuiWidget %swidgets[] = {", pfx);
            for (int wi = 0; wi < nw; wi++) {
                GuiWidget *w = &s->gui_widgets[wi];
                if (wi) fputs(", ", g_em->out);
                fprintf(g_em->out, "{'%c', %stexts[%d], ", w->kind, pfx, wi);
                if (w->kind == 'c') fprintf(g_em->out, "NULL, &v_%s", w->var_name);
                else if (w->var_name) fprintf(g_em->out, "&v_%s, NULL", w->var_name);
                else fputs("NULL, NULL", g_em->out);
                fputs(", \"\", 0, 0, 0, 0}", g_em->out);
            }
            if (nw == 0) fputs("{'l', \"\", NULL, NULL, \"\", 0, 0, 0, 0}", g_em->out);
            fputs("};\n", g_em->out);
            /* Headless transcript (mirrors the interpreter exactly). */
            em_ind(g_em->indent);
            fputs("if (getenv(\"ROLANG_GUI_HEADLESS\") && getenv(\"ROLANG_GUI_HEADLESS\")[0]) {\n", g_em->out);
            g_em->indent++;
            em_ind(g_em->indent);
            fprintf(g_em->out, "printf(\"window: %%s\\n\", %stitle);\n", pfx);
            for (int wi = 0; wi < nw; wi++) {
                GuiWidget *w = &s->gui_widgets[wi];
                const char *wn = w->kind == 'l' ? "label" : w->kind == 'b' ? "button" :
                                 w->kind == 'e' ? "entry" : "checkbox";
                em_ind(g_em->indent);
                if (w->var_name)
                    fprintf(g_em->out, "printf(\"%s \\\"%%s\\\" as %s\\n\", %stexts[%d]);\n",
                            wn, w->var_name, pfx, wi);
                else
                    fprintf(g_em->out, "printf(\"%s \\\"%%s\\\"\\n\", %stexts[%d]);\n", wn, pfx, wi);
            }
            g_em->indent--;
            em_ind(g_em->indent);
            fputs("} else {\n", g_em->out);
            g_em->indent++;
            em_ind(g_em->indent);
            fprintf(g_em->out, "struct RoGuiWin *%s = ro_gui_open(%stitle, %swidgets, %d);\n",
                    hname, pfx, pfx, nw);
            em_ind(g_em->indent);
            fprintf(g_em->out, "if (!%s) { fprintf(stderr, \"error[state]: cannot open display (set ROLANG_GUI_HEADLESS=1 to run without a window)\\n\"); exit(10); }\n", hname);
            if (g_em->gui_depth < 16)
                g_em->gui_handles[g_em->gui_depth++] = xstrdup(hname);
            em_ind(g_em->indent);
            fprintf(g_em->out, "ro_gui_draw(%s, %swidgets, %d);\n", hname, pfx, nw);
            em_ind(g_em->indent);
            fprintf(g_em->out, "while (!ro_gui_closed(%s)) {\n", hname);
            g_em->indent++;
            em_ind(g_em->indent);
            fprintf(g_em->out, "int64_t %sbtn = -1;\n", pfx);
            em_ind(g_em->indent);
            fprintf(g_em->out, "int64_t %sev = ro_gui_next(%s, %swidgets, %d, &%sbtn);\n",
                    pfx, hname, pfx, nw, pfx);
            em_ind(g_em->indent);
            fprintf(g_em->out, "if (%sev == 2) break;\n", pfx);
            em_ind(g_em->indent);
            fprintf(g_em->out, "if (%sev == 1) switch (%sbtn) {\n", pfx, pfx);
            g_em->indent++;
            for (int wi = 0; wi < nw; wi++) {
                GuiWidget *w = &s->gui_widgets[wi];
                if (w->kind != 'b' || !w->body) continue;
                em_ind(g_em->indent);
                fprintf(g_em->out, "case %d: {\n", wi);
                g_em->indent++;
                em_stmt(w->body);
                em_ind(g_em->indent);
                fputs("break; }\n", g_em->out);
                g_em->indent--;
            }
            g_em->indent--;
            em_ind(g_em->indent);
            fputs("}\n", g_em->out);
            em_ind(g_em->indent);
            fprintf(g_em->out, "if (!ro_gui_closed(%s)) ro_gui_draw(%s, %swidgets, %d);\n",
                    hname, hname, pfx, nw);
            g_em->indent--;
            em_ind(g_em->indent);
            fputs("}\n", g_em->out);
            if (g_em->gui_depth > 0) g_em->gui_depth--;
            em_ind(g_em->indent);
            fprintf(g_em->out, "ro_gui_close(%s);\n", hname);
            g_em->indent--;
            em_ind(g_em->indent);
            fputs("}\n", g_em->out);
            for (int wi = 0; wi < nw; wi++) {
                GuiWidget *w = &s->gui_widgets[wi];
                if (!w->var_name || w->kind == 'c') continue;
                em_ind(g_em->indent);
                fprintf(g_em->out, "ro_release_str(v_%s);\n", w->var_name);
            }
            em_var_pop_scope();
            g_em->indent = saved_indent;
            em_ind(g_em->indent);
            fputs("}\n", g_em->out);
            return;
        }
        case ST_LET: {
            em_ind(g_em->indent);
            em_stmt_inline(s);
            fputs(";\n", g_em->out);
            return;
        }
        case ST_ASSIGN: {
            if (s->target) {
                if (s->target->kind == EX_INDEX) {
                    char *bt = em_infer_type(s->target->left);
                    char *elem = em_is_array_type(bt) ? ct_inner_type(bt) : xstrdup("unknown");
                    int id = em_tmp();
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "(void)({ struct %s *__a%d = ", em_array_struct_name(bt), id);
                    em_expr(s->target->left, bt);
                    fprintf(g_em->out, "; int64_t __i%d = ", id);
                    em_expr(s->target->right, "i64");
                    fprintf(g_em->out, "; if (__i%d < 0 || __i%d >= __a%d->count) ro_index_err(__i%d, __a%d->count); %s __v%d = ",
                            id, id, id, id, id, em_ctype(elem), id);
                    if (s->op == T_ASSIGN) {
                        em_expr(s->expr, elem);
                    } else if (s->op == T_SLASHEQ || s->op == T_PERCENTEQ) {
                        int isf = strcmp(elem, "f64") == 0;
                        fprintf(g_em->out, "ro_%s(__a%d->elems[__i%d], ",
                                s->op == T_SLASHEQ ? (isf ? "div_f64" : "div_i64")
                                                   : (isf ? "mod_f64" : "mod_i64"), id, id);
                        em_expr(s->expr, elem);
                        fputc(')', g_em->out);
                    } else if (strcmp(elem, "string") == 0 && s->op == T_PLUSEQ) {
                        fprintf(g_em->out, "ro_str_append_owned(__a%d->elems[__i%d], ", id, id);
                        em_expr(s->expr, "string");
                        fputc(')', g_em->out);
                    } else {
                        fprintf(g_em->out, "__a%d->elems[__i%d] %s ", id, id,
                                em_binary_op(compound_op_to_binary(s->op)));
                        em_expr(s->expr, elem);
                    }
                    /* Retain new (if aliasing) before releasing old:
                     * self-assignment must not transiently hit zero.
                     * (Plain assign only.) */
                    if (s->op == T_ASSIGN && em_is_owned_type(elem) &&
                        ((s->expr->kind == EX_VAR || s->expr->kind == EX_FIELD ||
                         s->expr->kind == EX_INDEX || s->expr->kind == EX_TRY || s->expr->kind == EX_METHOD) && !em_produces_owned(s->expr))) {
                        char eb[64];
                        snprintf(eb, sizeof eb, "__v%d", id);
                        char *rc = em_retain_call(elem, eb);
                        if (rc) { fprintf(g_em->out, "; %s", rc); free(rc); }
                    }
                    if (s->op == T_ASSIGN && em_is_owned_type(elem)) {
                        char oldbuf[64];
                        snprintf(oldbuf, sizeof oldbuf, "__a%d->elems[__i%d]", id, id);
                        char *rel = em_release_call(elem, oldbuf);
                        if (rel) { fprintf(g_em->out, "; %s", rel); free(rel); }
                    }
                    if (!em_is_owned_type(elem)) {
                        fprintf(g_em->out, "; __a%d->elems[__i%d] = __v%d; ", id, id, id);
                    } else {
                        fprintf(g_em->out, "; ro_arr_set((void **)&__a%d->elems, __a%d->count, __i%d, &__v%d, sizeof(%s)); ",
                                id, id, id, id, em_ctype(elem));
                    }
                    fputs("0; });\n", g_em->out);
                    free(elem);
                    return;
                }
                char *bt = em_infer_type(s->target->left);
                const FieldDef *fd = NULL;
                ClassDef *cd = find_class(bt);
                if (cd) for (int i = 0; i < cd->field_count; i++)
                    if (strcmp(cd->fields[i].name, s->target->name) == 0) fd = &cd->fields[i];
                em_ind(g_em->indent);
                if (s->op == T_SLASHEQ || s->op == T_PERCENTEQ) {
                    int id = em_tmp();
                    int isf = fd && strcmp(fd->decl_type, "f64") == 0;
                    fprintf(g_em->out, "({ %s __o%d = ", em_ctype(bt), id);
                    em_expr(s->target->left, bt);
                    fprintf(g_em->out, "; __o%d->f_%s = ro_%s(__o%d->f_%s, ",
                            id, s->target->name,
                            s->op == T_SLASHEQ ? (isf ? "div_f64" : "div_i64")
                                               : (isf ? "mod_f64" : "mod_i64"),
                            id, s->target->name);
                    em_expr(s->expr, fd ? fd->decl_type : NULL);
                    fputs("); })\n", g_em->out);
                    return;
                }
                /* String field += : concat into a fresh box, release old. */
                if (fd && strcmp(fd->decl_type, "string") == 0 && s->op == T_PLUSEQ) {
                    int id = em_tmp();
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "({ %s __o%d = ", em_ctype(bt), id);
                    em_expr(s->target->left, bt);
                    fprintf(g_em->out, "; char* __nv%d = ro_str_append_owned(__o%d->f_%s, (", id, id, s->target->name);
                    em_expr(s->expr, "string");
                    fprintf(g_em->out, ")); __o%d->f_%s = __nv%d; });\n",
                            id, s->target->name, id);
                    return;
                }
                /* Field assignment of a ref-typed field: release old,
                 * retain new if it aliases an existing holder. */
                if (s->op == T_ASSIGN && fd && em_is_owned_type(fd->decl_type)) {
                    int id = em_tmp();
                    char field_expr[1024];
                    snprintf(field_expr, sizeof field_expr, "v_");
                    (void)field_expr;
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "({ %s __o%d = ", em_ctype(bt), id);
                    em_expr(s->target->left, bt);
                    fprintf(g_em->out, "; %s __nv%d = ", em_ctype(fd->decl_type), id);
                    em_expr(s->expr, fd->decl_type);
                    fprintf(g_em->out, "; %s __old%d = __o%d->f_%s; __o%d->f_%s = __nv%d; ",
                            em_ctype(fd->decl_type), id, id, s->target->name, id,
                            s->target->name, id);
                    if ((s->expr->kind == EX_VAR || s->expr->kind == EX_FIELD ||
                        s->expr->kind == EX_INDEX || s->expr->kind == EX_TRY || s->expr->kind == EX_METHOD) && !em_produces_owned(s->expr)) {
                        char eb[64];
                        snprintf(eb, sizeof eb, "__nv%d", id);
                        char *rc = em_retain_call(fd->decl_type, eb);
                        if (rc) { fprintf(g_em->out, "%s; ", rc); free(rc); }
                    }
                    {
                        char relbuf[1024];
                        snprintf(relbuf, sizeof relbuf, "__old%d", id);
                        char *rel = em_release_call(fd->decl_type, relbuf);
                        if (rel) { fprintf(g_em->out, "%s; ", rel); free(rel); }
                    }
                    fprintf(g_em->out, "(void)__old%d; });\n", id);
                    return;
                }
                fputc('(', g_em->out);
                em_expr(s->target->left, bt);
                fprintf(g_em->out, ")->f_%s %s ", s->target->name, em_compound_suffix(s->op));
                em_expr(s->expr, fd ? fd->decl_type : NULL);
                fputs(";\n", g_em->out);
                return;
            }
            if (!em_var_type(s->name) && s->op == T_ASSIGN &&
                strcmp(s->name, "nmap") == 0 && g_em->prog && g_em->prog->imported_nmap) {
                /* nmap ritual: `nmap = map_string;` defines nmap */
                s->kind = ST_LET;
                em_stmt(s);
                s->kind = ST_ASSIGN;
                return;
            }
            const char *vt = em_var_type(s->name);
            /* Plain assignment of a ref-typed variable: evaluate the
             * new value into a temp, release the old, store the temp
             * (retaining it first if the source aliases an existing
             * holder, since the temp then borrows that holder's ref). */
            if (s->op == T_ASSIGN && vt && em_is_owned_type(vt)) {
                char cname[512];
                int id = em_tmp();
                snprintf(cname, sizeof cname, "v_%s", s->name);
                char oldbuf[1024];
                snprintf(oldbuf, sizeof oldbuf, "__old%d", id);
                const char *vorigin = em_var_gen_origin(s->name);
                char vctbuf[600];
                const char *vct = vt;
                if (vorigin) {
                    snprintf(vctbuf, sizeof vctbuf, "struct GenCl_%s *", vorigin);
                    vct = vctbuf;
                } else vct = em_ctype(vt);
                char *rel;
                if (vorigin) {
                    rel = xmalloc(strlen(vorigin) + strlen(oldbuf) + 32);
                    sprintf(rel, "ro_release_GenCl_%s(%s)", vorigin, oldbuf);
                } else rel = em_release_call(vt, oldbuf);
                const char *eorigin = NULL;
                char ectbuf[600];
                const char *ect = vct;
                if (s->expr->kind == EX_CLOSURE) {
                    FuncDef *elf = find_function(s->expr->name);
                    if (elf && elf->type_param_count > 0) eorigin = elf->name;
                } else if (s->expr->kind == EX_VAR) {
                    eorigin = em_var_gen_origin(s->expr->name);
                }
                if (eorigin && vorigin && strcmp(eorigin, vorigin) != 0) {
                    em_emit_gencl_struct(eorigin);
                    snprintf(ectbuf, sizeof ectbuf, "struct GenCl_%s *", eorigin);
                    ect = ectbuf;
                }
                em_ind(g_em->indent);
                fprintf(g_em->out, "({ %s __nv%d = ", ect, id);
                {
                    const char *save_hint = g_em_expected;
                    g_em_expected = vt;
                    em_expr(s->expr, vt);
                    g_em_expected = save_hint;
                }
                if (ect != vct)
                    fprintf(g_em->out, "; %s __old%d = %s; %s = (%s)__nv%d; ",
                            vct, id, cname, cname, vct, id);
                else
                    fprintf(g_em->out, "; %s __old%d = %s; %s = __nv%d; ",
                            vct, id, cname, cname, id);
                if ((s->expr->kind == EX_VAR || s->expr->kind == EX_FIELD ||
                    s->expr->kind == EX_INDEX || s->expr->kind == EX_TRY || s->expr->kind == EX_METHOD) && !em_produces_owned(s->expr)) {
                    char eb[64];
                    snprintf(eb, sizeof eb, "__nv%d", id);
                    char *rc = em_retain_call(vt, eb);
                    if (rc) { fprintf(g_em->out, "%s; ", rc); free(rc); }
                }
                if (rel) fprintf(g_em->out, "%s; ", rel);
                free(rel);
                fprintf(g_em->out, "(void)__old%d; });\n", id);
                return;
            }
            em_ind(g_em->indent);
            if (vt && strcmp(vt, "string") == 0 && s->op == T_PLUSEQ) {
                int id = em_tmp();
                fprintf(g_em->out, "({ char* __nv%d = ro_str_append_owned(v_%s, (", id, s->name);
                em_expr(s->expr, "string");
                fprintf(g_em->out, ")); v_%s = __nv%d; });\n", s->name, id);
                return;
            }
            if (s->op == T_SLASHEQ || s->op == T_PERCENTEQ) {
                int isf = vt && strcmp(vt, "f64") == 0;
                fprintf(g_em->out, "v_%s = ro_%s(v_%s, ", s->name,
                        s->op == T_SLASHEQ ? (isf ? "div_f64" : "div_i64")
                                           : (isf ? "mod_f64" : "mod_i64"), s->name);
                /* current value passed as first arg via v_<name> above */
                em_expr(s->expr, vt);
                fputs(");\n", g_em->out);
                return;
            }
            if (vt && strcmp(vt, "i32") == 0 && s->op != T_SLASHEQ && s->op != T_PERCENTEQ) {
                fprintf(g_em->out, "v_%s = (int32_t)((int64_t)v_%s %s (int64_t)(", s->name, s->name,
                        em_binary_op(compound_op_to_binary(s->op)));
                em_expr(s->expr, "i32");
                fputs("));\n", g_em->out);
                return;
            }
            fprintf(g_em->out, "v_%s %s ", s->name, em_compound_suffix(s->op));
            {
                const char *save_hint = g_em_expected;
                g_em_expected = vt;
                em_expr(s->expr, vt);
                g_em_expected = save_hint;
            }
            fputs(";\n", g_em->out);
            return;
        }
        case ST_INCDEC: {
            if (s->target) {
                char *bt = em_infer_type(s->target->left);
                if (s->target->kind == EX_INDEX) {
                    char *elem = em_is_array_type(bt) ? ct_inner_type(bt) : xstrdup("unknown");
                    int id = em_tmp();
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "(void)({ struct %s *__a%d = ", em_array_struct_name(bt), id);
                    em_expr(s->target->left, bt);
                    fprintf(g_em->out, "; int64_t __i%d = ", id);
                    em_expr(s->target->right, "i64");
                    fprintf(g_em->out, "; if (__i%d < 0 || __i%d >= __a%d->count) ro_index_err(__i%d, __a%d->count); __a%d->elems[__i%d] = (%s)(__a%d->elems[__i%d] %s 1); 0; });\n",
                            id, id, id, id, id, id, id, em_ctype(elem), id, id,
                            s->delta > 0 ? "+" : "-");
                    free(elem);
                    return;
                }
                em_ind(g_em->indent);
                fputc('(', g_em->out);
                em_expr(s->target->left, bt);
                fprintf(g_em->out, ")->f_%s%s;\n", s->target->name, s->delta > 0 ? "++" : "--");
                return;
            }
            {
                const char *vt = em_var_type(s->name);
                if (vt && strcmp(vt, "i32") == 0) {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "v_%s = (int32_t)((int64_t)v_%s %s 1);\n",
                            s->name, s->name, s->delta > 0 ? "+" : "-");
                    return;
                }
            }
            em_fmtln("v_%s%s;", s->name, s->delta > 0 ? "++" : "--");
            return;
        }
        case ST_IF: {
            em_ind(g_em->indent);
            fputs("if (", g_em->out);
            em_truthy(s->cond);
            fputs(") ", g_em->out);
            em_stmt(s->then_stmt);
            if (s->else_stmt) {
                em_line("else");
                em_stmt(s->else_stmt);
            }
            return;
        }
        case ST_CONSULTATE: {
            char *st = em_infer_type(s->expr);
            EnumDef *ed = find_enum_fwd(st);
            int id = em_tmp();
            em_ind(g_em->indent);
            fprintf(g_em->out, "{ struct %s *__cv%d = ", em_enum_cname(st), id);
            em_expr(s->expr, st);
            fprintf(g_em->out, "; switch ((int)__cv%d->variant) {\n", id);
            g_em->indent++;
            for (int arm = 0; arm < s->arm_count; arm++) {
                const char *pat = s->arm_patterns[arm];
                const char *vname = pat;
                const char *dc = strstr(pat, "::");
                if (dc) vname = dc + 2;
                int vi = -1;
                if (ed) {
                    for (int v = 0; v < ed->variant_count; v++)
                        if (strcmp(ed->variants[v].name, vname) == 0) { vi = v; break; }
                }
                em_var_push_scope();
                if (strcmp(pat, "_") == 0) {
                    em_line("default: {");
                } else {
                    em_fmtln("case %d: {", vi);
                }
                g_em->indent++;
                /* bind payload fields */
                if (vi >= 0 && ed) {
                    for (int b2 = 0; b2 < s->arm_binding_counts[arm] &&
                                     b2 < ed->variants[vi].payload_count; b2++) {
                        const char *pt = ed->variants[vi].payload_types[b2];
                        em_emit_struct_for(pt);
                        em_fmtln("%s v_%s = __cv%d->u.v%d.p%d;", em_ctype(pt),
                                 s->arm_bindings[arm][b2], id, vi, b2);
                        em_var_declare(s->arm_bindings[arm][b2], pt);
                    }
                }
                em_stmt(s->arm_bodies[arm]);
                g_em->indent--;
                em_line("break; }");
                em_var_pop_scope();
            }
            g_em->indent--;
            em_line("}");
            em_line("}");
            return;
        }
        case ST_WHILE: {
            em_ind(g_em->indent);
            fputs("while (", g_em->out);
            em_truthy(s->cond);
            fputs(") ", g_em->out);
            g_em->loop_depth++;
            em_stmt(s->body);
            g_em->loop_depth--;
            return;
        }
        case ST_FOR_C: {
            em_var_push_scope();
            em_ind(g_em->indent);
            fputs("for (", g_em->out);
            if (s->init_stmt) em_stmt_inline(s->init_stmt);
            fputs("; ", g_em->out);
            if (s->cond) em_truthy(s->cond);
            fputs("; ", g_em->out);
            if (s->post_stmt) em_stmt_inline(s->post_stmt);
            fputs(") ", g_em->out);
            g_em->loop_depth++;
            em_stmt(s->body);
            g_em->loop_depth--;
            em_var_pop_scope();
            return;
        }
        case ST_FOR_RANGE: {
            /* Fill-loop idiom: `for i in a..b { xs.push(<scalar literal>); }`
             * becomes one capacity grow + a tight direct-fill loop (the
             * loop variable and the literal have no per-iteration side
             * effects, so this is semantics-preserving). */
            {
                Stmt *fb = s->body;
                Expr *fe = NULL;
                if (fb && fb->kind == ST_BLOCK && fb->count == 1 &&
                    fb->stmts[0]->kind == ST_EXPR && fb->stmts[0]->expr &&
                    fb->stmts[0]->expr->kind == EX_METHOD &&
                    strcmp(fb->stmts[0]->expr->name, "push") == 0 &&
                    fb->stmts[0]->expr->argc == 1 &&
                    fb->stmts[0]->expr->left &&
                    fb->stmts[0]->expr->left->kind == EX_VAR &&
                    (fb->stmts[0]->expr->args[0]->kind == EX_INT ||
                     fb->stmts[0]->expr->args[0]->kind == EX_FLOAT ||
                     fb->stmts[0]->expr->args[0]->kind == EX_BOOL ||
                     fb->stmts[0]->expr->args[0]->kind == EX_CHAR))
                    fe = fb->stmts[0]->expr;
                if (fe) {
                    char *at = em_var_type(fe->left->name);
                    if (at && em_is_array_type(at)) {
                        char *elem = ct_inner_type(at);
                        int id = em_tmp();
                        em_emit_struct_for(at);
                        em_var_push_scope();
                        em_ind(g_em->indent);
                        fprintf(g_em->out, "{ int64_t __rs%d = ", id);
                        em_expr(s->range_start, "i64");
                        fprintf(g_em->out, "; int64_t __re%d = ", id);
                        em_expr(s->range_end, "i64");
                        fprintf(g_em->out, "; struct %s *__arrF%d = v_%s; ", em_array_struct_name(at), id, fe->left->name);
                        fprintf(g_em->out, "int64_t __need%d = __re%d - __rs%d + %d; ", id, id, id, s->inclusive ? 1 : 0);
                        fprintf(g_em->out, "if (__need%d > 0) { ", id);
                        fprintf(g_em->out, "if (__arrF%d->count + __need%d > __arrF%d->cap) { ", id, id, id);
                        fprintf(g_em->out, "int64_t __ncap%d = __arrF%d->cap ? __arrF%d->cap : 8; ", id, id, id);
                        fprintf(g_em->out, "while (__ncap%d < __arrF%d->count + __need%d) __ncap%d *= 2; ", id, id, id, id);
                        fprintf(g_em->out, "__arrF%d->elems = xrealloc(__arrF%d->elems, (size_t)__ncap%d * sizeof(%s)); ", id, id, id, em_ctype(elem));
                        fprintf(g_em->out, "__arrF%d->cap = __ncap%d; } ", id, id);
                        fprintf(g_em->out, "for (int64_t __fillk%d = 0; __fillk%d < __need%d; __fillk%d++) ", id, id, id, id);
                        fprintf(g_em->out, "__arrF%d->elems[__arrF%d->count + __fillk%d] = (%s)(", id, id, id, em_ctype(elem));
                        em_expr(fe->args[0], elem);
                        fprintf(g_em->out, "); __arrF%d->count += __need%d; } }\n",
                                id, id);
                        em_var_pop_scope();
                        free(elem);
                        return;
                    }
                }
            }
            em_var_push_scope();
            int id = em_tmp();
            em_ind(g_em->indent);
            fprintf(g_em->out, "{ int64_t __rs%d = ", id);
            em_expr(s->range_start, "i64");
            fprintf(g_em->out, "; int64_t __re%d = ", id);
            em_expr(s->range_end, "i64");
            fprintf(g_em->out, "; for (int64_t v_%s = __rs%d; v_%s %s __re%d; v_%s++) ",
                    s->name, id, s->name, s->inclusive ? "<=" : "<", id, s->name);
            em_var_declare(s->name, "i64");
            g_em->loop_depth++;
            em_stmt(s->body);
            g_em->loop_depth--;
            em_line("}");
            em_var_pop_scope();
            return;
        }
        case ST_FOR_EACH: {
            char *ct = em_infer_type(s->expr);
            int id = em_tmp();
            em_var_push_scope();
            em_ind(g_em->indent);
            fprintf(g_em->out, "{ ");
            if (strcmp(ct, "string") == 0) {
                fprintf(g_em->out, "const char *__coll%d = ", id);
                em_expr(s->expr, "string");
                /* ASCII strings take a plain byte loop (no per-char
                 * decode call); anything else uses the UTF-8 cursor. */
                fprintf(g_em->out, "; if (ro_utf8_is_ascii(__coll%d)) { for (const char *__cur%d = __coll%d; *__cur%d; __cur%d++) { int64_t v_%s = (int64_t)(unsigned char)*__cur%d; ",
                        id, id, id, id, id, s->name, id);
                em_var_declare(s->name, "char");
                fputc('\n', g_em->out);
                g_em->indent++;
                g_em->loop_depth++;
                em_stmt(s->body);
                g_em->loop_depth--;
                g_em->indent--;
                em_line("} } else {");
                fprintf(g_em->out, "for (const char *__cur%d = __coll%d; *__cur%d; ) { size_t __adv%d; int64_t v_%s = ro_utf8_decode(__cur%d, &__adv%d); __cur%d += __adv%d; ",
                        id, id, id, id, s->name, id, id, id, id);
                em_var_declare(s->name, "char");
                fputc('\n', g_em->out);
                g_em->indent++;
                g_em->loop_depth++;
                em_stmt(s->body);
                g_em->loop_depth--;
                g_em->indent--;
                em_line("} } }");
                em_var_pop_scope();
                return;
            } else {
                char *elem = em_is_array_type(ct) ? ct_inner_type(ct) : xstrdup("unknown");
                em_emit_struct_for(ct);
                fprintf(g_em->out, "struct %s *__coll%d = ", em_array_struct_name(ct), id);
                em_expr(s->expr, ct);
                fprintf(g_em->out, "; for (int64_t __i%d = 0; __i%d < __coll%d->count; __i%d++) { %s v_%s = __coll%d->elems[__i%d]; ",
                        id, id, id, id, em_ctype(elem), s->name, id, id);
                em_var_declare(s->name, elem);
                free(elem);
            }
            fputc('\n', g_em->out);
            g_em->indent++;
            g_em->loop_depth++;
            em_stmt(s->body);
            g_em->loop_depth--;
            g_em->indent--;
            em_line("} }");
            em_var_pop_scope();
            return;
        }
        case ST_RETURN: {
            if (s->expr) {
                em_ind(g_em->indent);
                fputs("__ret_val = ", g_em->out);
                {
                    const char *save_hint = g_em_expected;
                    g_em_expected = g_em->cur_ret_type;
                    em_expr(s->expr, g_em->cur_ret_type);
                    g_em_expected = save_hint;
                }
                fputs(";\n", g_em->out);
                /* Returning an alias (variable/field/element): retain
                 * it for the caller before cleanup releases ours. */
                if (g_em->cur_ret_type && em_is_owned_type(g_em->cur_ret_type) &&
                    ((s->expr->kind == EX_VAR || s->expr->kind == EX_FIELD ||
                     s->expr->kind == EX_INDEX || s->expr->kind == EX_TRY || s->expr->kind == EX_METHOD) && !em_produces_owned(s->expr))) {
                    char *rc = em_retain_call(g_em->cur_ret_type, "__ret_val");
                    if (rc) {
                        char *st = xmalloc(strlen(rc) + 2);
                        sprintf(st, "%s;", rc);
                        em_line(st);
                        free(st);
                        free(rc);
                    }
                }
            }
            em_line("goto __cleanup;");
            return;
        }
        case ST_BREAK: em_line("break;"); return;
        case ST_CONTINUE: em_line("continue;"); return;
        case ST_DEFER: {
            Expr *e = s->expr;
            int id = g_em->defer_counter++;
            /* Capture-now (Go rule): evaluate receiver/args into a heap
             * context; the thunk (in the thunks stream) runs it later. */
            char recv_type[256] = "";
            const char *recv_ctype = NULL;
            char **arg_types = NULL;
            int narr = e->argc;
            if (e->kind == EX_METHOD) {
                char *bt = em_infer_type(e->left);
                snprintf(recv_type, sizeof recv_type, "%s", bt);
                recv_ctype = em_ctype(bt);
                em_emit_struct_for(bt);
            }
            /* Deferred closure call (B9): callee captured now too. */
            int defer_closure = 0;
            char *defer_ft = NULL;
            Expr *defer_callee = NULL;
            const char *defer_var = NULL;
            const char *defer_field = NULL;
            char **defer_pts = NULL;
            int defer_npt = 0;
            char *defer_ret = NULL;
            if (e->kind == EX_INVOKE) {
                defer_ft = em_infer_type(e->left);
                if (em_is_fn_type(defer_ft)) { defer_closure = 1; defer_callee = e->left; }
            } else if (e->kind == EX_CALL && !find_function(e->name) && !find_class(e->name)) {
                const char *vt = em_var_type(e->name);
                if (vt && em_is_fn_type(vt)) {
                    defer_ft = xstrdup(vt); defer_closure = 1; defer_var = e->name;
                }
            } else if (e->kind == EX_METHOD &&
                       !find_method_virtual(recv_type, NULL, e->name)) {
                ClassDef *fcd = find_class(recv_type);
                if (fcd) {
                    FieldDef **allf = NULL;
                    int nallf = class_all_fields(fcd, &allf);
                    for (int fi = 0; fi < nallf; fi++)
                        if (strcmp(allf[fi]->name, e->name) == 0 &&
                            em_is_fn_type(allf[fi]->decl_type)) {
                            defer_ft = xstrdup(allf[fi]->decl_type);
                            defer_closure = 1; defer_field = e->name;
                        }
                    free(allf);
                }
            }
            if (defer_closure) {
                em_emit_struct_for(defer_ft);
                em_fn_sig_parse(defer_ft, &defer_pts, &defer_npt, &defer_ret);
            }
            if (narr > 0) {
                arg_types = xmalloc(sizeof(char *) * (size_t)narr);
                for (int i = 0; i < narr; i++) {
                    arg_types[i] = (defer_closure && i < defer_npt)
                        ? xstrdup(defer_pts[i]) : em_infer_type(e->args[i]);
                    if (e->kind != EX_PRINT) em_emit_struct_for(arg_types[i]);
                }
            }
            /* ctx struct (types stream) */
            {
                FILE *prev = em_switch(g_em->f_types);
                fprintf(g_em->out, "typedef struct RoDeferCtx_%d {\n", id);
                if (e->kind == EX_PRINT) {
                    fprintf(g_em->out, "    const char *fmt; const char *file; int line; RoVal args[%d]; int nargs;\n",
                            narr > 1 ? narr - 1 : 1);
                } else {
                    if (e->kind == EX_METHOD)
                        fprintf(g_em->out, "    %s base;\n", recv_ctype);
                    if (defer_closure)
                        fprintf(g_em->out, "    %s cl;\n", em_ctype(defer_ft));
                    for (int i = 0; i < narr; i++)
                        fprintf(g_em->out, "    %s a%d;\n", em_ctype(arg_types[i]), i);
                }
                fprintf(g_em->out, "} RoDeferCtx_%d;\n", id);
                g_em->out = prev;
                (void)prev;
            }
            /* prototype */
            {
                FILE *prev = em_switch(g_em->f_proto);
                fprintf(g_em->out, "static void ro_defer_%d(void *p);\n", id);
                g_em->out = prev;
            }
            /* thunk definition */
            {
                FILE *prev = em_switch(g_em->f_thunks);
                fprintf(g_em->out, "static void ro_defer_%d(void *p) {\n    RoDeferCtx_%d *c = p;\n", id, id);
                if (defer_closure) {
                    fputs("    c->cl->call(c->cl->env", g_em->out);
                    for (int i = 0; i < narr; i++)
                        fprintf(g_em->out, ", c->a%d", i);
                    fputs(");\n", g_em->out);
                } else if (e->kind == EX_PRINT) {
                    const char *out = (e->name[0] == 'e') ? "stderr" : "stdout";
                    int newline = print_builtin_newline(e->name) || e->err_kind != NULL;
                    if (e->err_kind && e->fatal)
                        fprintf(g_em->out, "    ro_eprt_%s_fatal(%s, 1, c->file, c->line, c->fmt, c->nargs", e->err_kind, out);
                    else if (e->err_kind)
                        fprintf(g_em->out, "    ro_eprt_%s(%s, 1, c->file, c->line, c->fmt, c->nargs", e->err_kind, out);
                    else if (e->fatal)
                        fprintf(g_em->out, "    ro_eprt_unknown_fatal(%s, 1, c->file, c->line, c->fmt, c->nargs", out);
                    else
                        fprintf(g_em->out, "    ro_prt(%s, %d, c->file, c->line, c->fmt, c->nargs", out, newline);
                    for (int i = 1; i < narr; i++)
                        fprintf(g_em->out, ", c->args[%d]", i - 1);
                    fputs(");\n", g_em->out);
                } else if (e->kind == EX_METHOD) {
                    FuncDef *dtmpl = find_method_virtual(recv_type, NULL, e->name);
                    if (dtmpl && dtmpl->type_param_count > 0) {
                        /* Generic method: per-instantiation dispatcher. */
                        char **gargs = NULL;
                        int ngargs = 0, gowned = 0;
                        if (e->type_arg_count > 0) {
                            gargs = e->type_args;
                            ngargs = e->type_arg_count;
                        } else {
                            gargs = em_infer_generic(dtmpl->param_types, dtmpl->param_count,
                                                     arg_types, narr,
                                                     dtmpl->type_params, dtmpl->type_param_count,
                                                     dtmpl->name);
                            ngargs = dtmpl->type_param_count;
                            gowned = gargs != NULL;
                        }
                        if (gargs) {
                            GenDisp *gd = em_gdisp_ensure(recv_type, e->name, 0, dtmpl, gargs, ngargs);
                            fprintf(g_em->out, "    %s(c->base", gd->cname);
                            for (int i = 0; i < narr; i++)
                                fprintf(g_em->out, ", c->a%d", i);
                            fputs(");\n", g_em->out);
                            if (gowned) {
                                for (int i = 0; i < ngargs; i++) free(gargs[i]);
                                free(gargs);
                            }
                        } else {
                            fputs("    (void)0;\n", g_em->out);
                        }
                    } else {
                        char mangled[512];
                        snprintf(mangled, sizeof mangled, "%s.%s", recv_type, e->name);
                        em_fn_cname(mangled, g_em->out);
                        fputs("(c->base", g_em->out);
                        for (int i = 0; i < narr; i++)
                            fprintf(g_em->out, ", c->a%d", i);
                        fputs(");\n", g_em->out);
                    }
                } else if (e->kind == EX_CALL) {
                    if (is_io_builtin(e->name)) {
                        fprintf(g_em->out, "    (void)(%s(", e->name);
                        for (int i = 0; i < narr; i++)
                            fprintf(g_em->out, "%sc->a%d", i ? ", " : "", i);
                        fputs("));\n", g_em->out);
                    } else if (find_class(e->name) && !find_function(e->name)) {
                        ClassDef *dcd = em_resolve_ctor_class(e->name, e);
                        em_emit_struct_for(dcd ? dcd->name : e->name);
                        fprintf(g_em->out, "    (void)ro_ctor_%s(", em_type_suffix(dcd ? dcd->name : e->name));
                        for (int i = 0; i < narr; i++)
                            fprintf(g_em->out, "%sc->a%d", i ? ", " : "", i);
                        fputs(");\n", g_em->out);
                    } else if (strcmp(e->name, "ok") == 0) {
                        /* discarded result */
                        fputs("    (void)0; /* ok deferred: no-op */\n", g_em->out);
                    } else if (strncmp(e->name, "err_", 4) == 0) {
                        fputs("    (void)0; /* err deferred: no-op */\n", g_em->out);
                    } else {
                        FuncDef *dfn = find_function(e->name);
                        if (dfn && dfn->type_param_count > 0)
                            dfn = em_resolve_generic_fn(dfn, e);
                        em_fn_cname(dfn ? dfn->name : e->name, g_em->out);
                        fputc('(', g_em->out);
                        for (int i = 0; i < narr; i++)
                            fprintf(g_em->out, "%sc->a%d", i ? ", " : "", i);
                        fputs(");\n", g_em->out);
                    }
                }
                /* Release ctx-owned refs (captured aliases were
                 * retained at capture; fresh values transferred). */
                if (e->kind == EX_PRINT) {
                    for (int i = 1; i < narr; i++) {
                        char *at = em_infer_type(e->args[i]);
                        if (at && em_is_ref_type(at)) {
                            const char *sn = NULL;
                            char *tmp_s = NULL;
                            char *rel = em_release_name_for(at);
                            if (em_is_array_type(at)) sn = em_array_struct_name(at);
                            else if (em_is_fn_type(at)) tmp_s = em_closure_struct_name(at);
                            else if (find_class(at)) tmp_s = em_class_cname(at);
                            else if (find_enum_fwd(at)) tmp_s = em_enum_cname(at);
                            if (!sn) sn = tmp_s;
                            if (sn)
                                fprintf(g_em->out, "    if (c->args[%d].ptr) %s(((struct %s *)c->args[%d].ptr));\n",
                                        i - 1, rel, sn, i - 1);
                            free(tmp_s);
                            free(rel);
                        } else if (at && em_is_result_type(at)) {
                            char *sn = em_result_struct_name(at);
                            fprintf(g_em->out, "    ro_release_%s((struct %s *)c->args[%d].ptr); free(c->args[%d].ptr);\n",
                                    sn, sn, i - 1, i - 1);
                            free(sn);
                        } else if (at && strcmp(at, "string") == 0) {
                            fprintf(g_em->out, "    ro_release_str(c->args[%d].s);\n", i - 1);
                        }
                        free(at);
                    }
                } else {
                    int skip_args = (e->kind == EX_CALL && find_class(e->name) &&
                                     !find_function(e->name));
                    if (e->kind == EX_METHOD && em_is_owned_type(recv_type)) {
                        fputs("    ", g_em->out);
                        em_emit_temp_release(recv_type, "c->base");
                        fputs("\n", g_em->out);
                    }
                    if (defer_closure) {
                        fputs("    ", g_em->out);
                        em_emit_temp_release(defer_ft, "c->cl");
                        fputs("\n", g_em->out);
                    }
                    if (!skip_args) {
                        for (int i = 0; i < narr; i++) {
                            if (!arg_types || !em_is_owned_type(arg_types[i])) continue;
                            char eb[64];
                            snprintf(eb, sizeof eb, "c->a%d", i);
                            fputs("    ", g_em->out);
                            em_emit_temp_release(arg_types[i], eb);
                            fputs("\n", g_em->out);
                        }
                    }
                }
                fputs("}\n", g_em->out);
                g_em->out = prev;
            }
            /* capture code (body stream) */
            em_fmtln("RoDeferCtx_%d *c%d = xmalloc(sizeof *c%d);", id, id, id);
            if (e->kind == EX_METHOD) {
                em_ind(g_em->indent);
                fprintf(g_em->out, "c%d->base = ", id);
                em_expr(e->left, recv_type);
                fputs(";\n", g_em->out);
                /* retain: the thunk runs at function exit, after any
                 * enclosing block scopes have released their locals */
                if (em_is_owned_type(recv_type) && !em_produces_owned(e->left)) {
                    char eb[64];
                    snprintf(eb, sizeof eb, "c%d->base", id);
                    char *rc = em_retain_call(recv_type, eb);
                    if (rc) { em_ind(g_em->indent); fprintf(g_em->out, "%s;\n", rc); free(rc); }
                }
            }
            if (defer_closure) {
                em_ind(g_em->indent);
                fprintf(g_em->out, "c%d->cl = ", id);
                if (defer_var) fprintf(g_em->out, "v_%s", defer_var);
                else if (defer_field) fprintf(g_em->out, "c%d->base->f_%s", id, defer_field);
                else em_expr(defer_callee, defer_ft);
                fputs(";\n", g_em->out);
                if (defer_var || defer_field ||
                    (defer_callee && !em_produces_owned(defer_callee))) {
                    char eb[64];
                    snprintf(eb, sizeof eb, "c%d->cl", id);
                    char *rc = em_retain_call(defer_ft, eb);
                    if (rc) { em_ind(g_em->indent); fprintf(g_em->out, "%s;\n", rc); free(rc); }
                }
            }
            if (e->kind == EX_PRINT) {
                em_ind(g_em->indent);
                fprintf(g_em->out, "c%d->fmt = ", id);
                if (narr > 0) em_expr(e->args[0], "string");
                else fputs("\"\"", g_em->out);
                fputs(";\n", g_em->out);
                em_ind(g_em->indent);
                fprintf(g_em->out, "c%d->file = ", id);
                em_c_string(g_entry_path ? g_entry_path : "");
                fputs(";\n", g_em->out);
                em_fmtln("c%d->line = %d;", id, e->line);
                em_fmtln("c%d->nargs = %d;", id, narr > 1 ? narr - 1 : 0);
                for (int i = 1; i < narr; i++) {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "c%d->args[%d] = ", id, i - 1);
                    em_boxed(e->args[i]);
                    fputs(";\n", g_em->out);
                    /* retain boxed ref args for the deferred print */
                    {
                        char *at = em_infer_type(e->args[i]);
                        if (em_is_ref_type(at) && !em_produces_owned(e->args[i])) {
                            const char *sn = NULL;
                            char *tmp_s = NULL;
                            if (em_is_array_type(at)) sn = em_array_struct_name(at);
                            else if (em_is_fn_type(at)) tmp_s = em_closure_struct_name(at);
                            else if (find_class(at)) tmp_s = em_class_cname(at);
                            else if (find_enum_fwd(at)) tmp_s = em_enum_cname(at);
                            if (!sn) sn = tmp_s;
                            if (sn) {
                                em_ind(g_em->indent);
                                fprintf(g_em->out, "if (c%d->args[%d].ptr) ((struct %s *)c%d->args[%d].ptr)->refcount++;\n",
                                        id, i - 1, sn, id, i - 1);
                            }
                            free(tmp_s);
                        } else if (at && em_is_result_type(at) && !em_produces_owned(e->args[i])) {
                            /* boxed Result: heap copy in .ptr; retain payload */
                            char *sn = em_result_struct_name(at);
                            em_ind(g_em->indent);
                            fprintf(g_em->out, "ro_retain_%s((struct %s *)c%d->args[%d].ptr);\n",
                                    sn, sn, id, i - 1);
                            free(sn);
                        } else if (at && strcmp(at, "string") == 0 && !em_produces_owned(e->args[i])) {
                            em_ind(g_em->indent);
                            fprintf(g_em->out, "ro_str_retain(c%d->args[%d].s);\n", id, i - 1);
                        }
                        free(at);
                    }
                }
            } else {
                for (int i = 0; i < narr; i++) {
                    em_ind(g_em->indent);
                    fprintf(g_em->out, "c%d->a%d = ", id, i);
                    em_expr(e->args[i], arg_types[i]);
                    fputs(";\n", g_em->out);
                    {
                        char eb[64];
                        snprintf(eb, sizeof eb, "c%d->a%d", id, i);
                        char *rc = em_retain_call(arg_types[i], eb);
                        if (rc && !em_produces_owned(e->args[i])) { em_ind(g_em->indent); fprintf(g_em->out, "%s;\n", rc); free(rc); }
                        else free(rc);
                    }
                }
            }
            em_fmtln("ro_defer_push(&__defers, ro_defer_%d, c%d);", id, id);
            return;
        }
        case ST_EXPR: {
            /* Discarded fresh-owned values are released (temporaries
             * must not leak); borrowed values (variables, fields,
             * elements of existing holders) are left alone. */
            if (s->expr && em_is_owned_temp(s->expr)) {
                char *t = em_infer_type(s->expr);
                int id = em_tmp();
                char tb[64];
                snprintf(tb, sizeof tb, "__t%d", id);
                em_emit_struct_for(t);
                em_ind(g_em->indent);
                fprintf(g_em->out, "({ %s %s = ", em_ctype(t), tb);
                em_expr(s->expr, t);
                fprintf(g_em->out, "; ");
                {
                    char *rel = em_release_call(t, tb);
                    if (rel) { fprintf(g_em->out, "%s; ", rel); free(rel); }
                }
                fprintf(g_em->out, "(void)%s; });\n", tb);
                free(t);
                return;
            }
            em_ind(g_em->indent);
            em_expr(s->expr, NULL);
            fputs(";\n", g_em->out);
            return;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Functions, ctors, globals, main                                     */
/* ------------------------------------------------------------------ */

/* g_globals_saved_count: defined with the lambda registry above. */

/* Sync mutable-capture locals back into their env cells at function
 * exit (both cleanup labels route here). Skips captures shadowed by
 * a parameter or a top-level let of the same name. */
static void em_lambda_cell_writebacks(FuncDef *fn) {
    if (g_em_cur_lambda_idx < 0) return;
    EmLambdaInfo *info = &g_em_lambdas[g_em_cur_lambda_idx];
    for (int i = 0; i < info->cap_count; i++) {
        if (!info->cap_is_cell[i]) continue;
        int skip = 0;
        for (int pi = 0; pi < fn->param_count; pi++)
            if (strcmp(fn->param_names[pi], info->cap_names[i]) == 0) skip = 1;
        for (int bi = 0; bi < fn->body->count; bi++) {
            Stmt *bs = fn->body->stmts[bi];
            if (bs->kind == ST_LET && strcmp(bs->name, info->cap_names[i]) == 0) skip = 1;
        }
        if (skip) continue;
        fprintf(g_em->out, "    *(((struct Env_%s *)__env)->f_%s) = v_%s;\n",
                fn->name, info->cap_names[i], info->cap_names[i]);
    }
}

static void em_function(FuncDef *fn) {
    if (fn->type_param_count > 0) return;   /* generic template (B10) */
    if (fn->is_method && fn->class_name) {
        ClassDef *ocd = find_class(fn->class_name);
        if (ocd && classdef_is_template(ocd)) return;
    }
    g_em_expected = NULL;
    const char *ret = fn->ret_type ? fn->ret_type : "void";
    int is_void = strcmp(ret, "void") == 0;
    int is_result = em_is_result_type(ret);
    g_em->cur_ret_type = ret;
    g_em->cur_is_result = is_result;
    int depth_reg = em_is_plain_depth_fn(fn) && g_em_cur_lambda_idx < 0;
    int saved_depth_reg = g_em->cur_depth_reg;
    g_em->cur_depth_reg = depth_reg;
    /* Restore the globals env: collect_globals ran before bodies, but
     * earlier function emissions popped their scopes. Truncate back
     * to just the globals (which live below the saved count). */
    g_em->var_count = g_globals_saved_count;
    g_em->var_mark_depth = 0;
    g_em->owned_count = 0;
    g_em_hoisted_count = 0;
    g_em_hoisted_done_count = 0;
    em_emit_struct_for(ret);
    for (int i = 0; i < fn->param_count; i++) em_emit_struct_for(fn->param_types[i]);
    if (fn->is_method) em_emit_struct_for(fn->class_name);

    fprintf(g_em->out, "static %s ", em_ctype(ret));
    if (depth_reg) em_fn_cname_impl(fn->name, g_em->out);
    else em_fn_cname(fn->name, g_em->out);
    fputc('(', g_em->out);
    int first = 1;
    if (depth_reg) {
        fputs("int64_t __ro_depth", g_em->out);
        first = 0;
    }
    if (g_em_cur_lambda_idx >= 0) {
        /* Lambda definition: (void *__env, params...) */
        fputs("void *__env", g_em->out);
        first = 0;
    }
    if (fn->is_method) {
        fprintf(g_em->out, "struct %s *v_self", em_class_cname(fn->class_name));
        first = 0;
    }
    for (int i = 0; i < fn->param_count; i++) {
        fprintf(g_em->out, "%s%s v_%s", first ? "" : ", ",
                em_ctype(fn->param_types[i]), fn->param_names[i]);
        first = 0;
    }
    /* void params: (void) for empty */
    if (first) fputs("void", g_em->out);
    fputs(") {\n", g_em->out);

    g_em->indent = 1;
    em_var_push_scope();
    g_em->fn_base_depth = g_em->var_mark_depth;
    if (depth_reg) fprintf(g_em->out, "    if (__ro_depth > 1000) ro_depth_die(\"%s\");\n", fn->name);
    else fprintf(g_em->out, "    ro_depth_enter(\"%s\");\n", fn->name);
    if (!is_void) fprintf(g_em->out, "    %s __ret_val = { 0 };\n", em_ctype(ret));
    fputs("    RoDefer *__defers = NULL;\n", g_em->out);
    if (is_result) fputs("    const char *__prop_kind = NULL; char *__prop_msg = NULL;\n", g_em->out);
    if (fn->is_method) {
        em_var_declare_mut("self", fn->class_name, fn->mut_self);
        {
            ClassDef *own_cd = find_class(fn->class_name);
            if (own_cd && own_cd->parent_name) {
                em_var_declare_mut("super", own_cd->parent_name, fn->mut_self);
                fprintf(g_em->out, "    struct %s *v_super = (struct %s *)v_self;\n",
                        em_class_cname(own_cd->parent_name), em_class_cname(own_cd->parent_name));
            }
        }
        if (em_is_ref_type(fn->class_name)) {
            em_owned_add_force("v_self", fn->class_name, 1);
            fputs("    if (v_self) v_self->refcount++;\n", g_em->out);
        }
    }
    for (int i = 0; i < fn->param_count; i++) {
        em_var_declare_mut(fn->param_names[i], fn->param_types[i], fn->param_mutable[i]);
        if (em_is_owned_type(fn->param_types[i])) {
            char cname[512];
            snprintf(cname, sizeof cname, "v_%s", fn->param_names[i]);
            em_owned_add_force(cname, fn->param_types[i], 1);
            {
                char *rc = em_retain_call(fn->param_types[i], cname);
                if (rc) { fprintf(g_em->out, "    %s;\n", rc); free(rc); }
            }
        }
    }
    if (g_em_cur_lambda_idx >= 0) {
        /* Unpack captures (snapshot locals). A parameter with the same
         * name shadows its capture (matches checker seeding order). */
        EmLambdaInfo *info = &g_em_lambdas[g_em_cur_lambda_idx];
        for (int i = 0; i < info->cap_count; i++) {
            int shadowed = 0;
            for (int pi = 0; pi < fn->param_count; pi++)
                if (strcmp(fn->param_names[pi], info->cap_names[i]) == 0) shadowed = 1;
            if (shadowed) continue;
            em_var_declare_mut(info->cap_names[i], info->cap_types[i],
                               info->cap_is_cell[i] ? 1 : info->cap_is_mutable[i]);
            {
                char capctbuf[600];
                const char *capct = NULL;
                if (info->cap_gen_origins && info->cap_gen_origins[i]) {
                    snprintf(capctbuf, sizeof capctbuf, "struct GenCl_%s *",
                             info->cap_gen_origins[i]);
                    capct = capctbuf;
                    em_var_set_gen_origin(info->cap_names[i], info->cap_gen_origins[i]);
                } else capct = em_ctype(info->cap_types[i]);
                if (info->cap_is_cell[i])
                    fprintf(g_em->out, "    %s v_%s = *(((struct Env_%s *)__env)->f_%s);\n",
                            capct, info->cap_names[i],
                            fn->name, info->cap_names[i]);
                else
                    fprintf(g_em->out, "    %s v_%s = ((struct Env_%s *)__env)->f_%s;\n",
                            capct, info->cap_names[i],
                            fn->name, info->cap_names[i]);
            }
            if (em_is_owned_type(info->cap_types[i])) {
                char cname[512];
                snprintf(cname, sizeof cname, "v_%s", info->cap_names[i]);
                if (info->cap_gen_origins && info->cap_gen_origins[i])
                    em_owned_add_gen(cname, info->cap_types[i], info->cap_gen_origins[i]);
                else
                    em_owned_add_force(cname, info->cap_types[i], 1);
                {
                    char *rc = em_retain_call(info->cap_types[i], cname);
                    if (rc) { fprintf(g_em->out, "    %s;\n", rc); free(rc); }
                }
            }
        }
    }

    /* Hoist NULL declarations for top-level reference-typed lets so
     * early returns before the let release a defined NULL. */
    if (fn->body) {
        for (int i = 0; i < fn->body->count; i++) {
            Stmt *bs = fn->body->stmts[i];
            if (bs->kind != ST_LET) continue;
            char *decl_owned = NULL;
            const char *decl = bs->decl_type;
            if (!decl) { decl_owned = em_infer_type(bs->expr); decl = decl_owned; }
            int shadow_param = 0;
            for (int pi2 = 0; pi2 < fn->param_count; pi2++)
                if (strcmp(fn->param_names[pi2], bs->name) == 0) shadow_param = 1;
            if (g_em_cur_lambda_idx >= 0) {
                EmLambdaInfo *inf2 = &g_em_lambdas[g_em_cur_lambda_idx];
                for (int ci2 = 0; ci2 < inf2->cap_count; ci2++)
                    if (strcmp(inf2->cap_names[ci2], bs->name) == 0) shadow_param = 1;
            }
            if (decl && !shadow_param && em_is_owned_type(decl) &&
                !em_hoisted_has(g_em_hoisted, g_em_hoisted_count, bs->name)) {
                const char *horigin = NULL;
                char hctbuf[600];
                const char *hct = NULL;
                if (em_type_is_generic_fn(decl)) {
                    if (bs->expr && bs->expr->kind == EX_CLOSURE) {
                        FuncDef *hlf = find_function(bs->expr->name);
                        if (hlf && hlf->type_param_count > 0) horigin = hlf->name;
                    } else if (bs->expr && bs->expr->kind == EX_VAR) {
                        horigin = em_var_gen_origin(bs->expr->name);
                        if (!horigin) {
                            for (int j = 0; j < i; j++) {
                                Stmt *ps = fn->body->stmts[j];
                                if (ps->kind == ST_LET && ps->name &&
                                    strcmp(ps->name, bs->expr->name) == 0 &&
                                    ps->expr && ps->expr->kind == EX_CLOSURE) {
                                    FuncDef *hlf = find_function(ps->expr->name);
                                    if (hlf && hlf->type_param_count > 0) horigin = hlf->name;
                                }
                            }
                        }
                    }
                    if (horigin) {
                        em_emit_gencl_struct(horigin);
                        snprintf(hctbuf, sizeof hctbuf, "struct GenCl_%s *", horigin);
                        hct = hctbuf;
                    }
                }
                if (!hct) {
                    em_emit_struct_for(decl);
                    hct = em_ctype(decl);
                }
                if (g_em_hoisted_count >= g_em_hoisted_cap) {
                    g_em_hoisted_cap = g_em_hoisted_cap ? g_em_hoisted_cap * 2 : 16;
                    g_em_hoisted = xrealloc(g_em_hoisted, (size_t)g_em_hoisted_cap * sizeof(char *));
                }
                g_em_hoisted[g_em_hoisted_count++] = bs->name;
                fprintf(g_em->out, "    %s v_%s = %s;\n", hct, bs->name,
                        em_is_result_type(decl) ? "{0}" : "NULL");
                em_var_declare_mut(bs->name, decl, bs->is_mutable);
                if (horigin) em_var_set_gen_origin(bs->name, horigin);
            }
            free(decl_owned);
        }
    }

    g_em->in_function_top = 1;
    for (int i = 0; i < fn->body->count; i++) em_stmt(fn->body->stmts[i]);
    g_em->in_function_top = 0;

    fputs("    goto __cleanup;\n", g_em->out);
    fputs("__cleanup:\n", g_em->out);
    if (depth_reg) fputs("    if (__defers) { ro_depth = __ro_depth; ro_run_defers(&__defers); }\n", g_em->out);
    else fputs("    ro_run_defers(&__defers);\n", g_em->out);
    em_lambda_cell_writebacks(fn);
    for (int i = g_em->owned_count - 1; i >= 0; i--) {
        char *rc = em_owned_release_call(i);
        if (rc) { fprintf(g_em->out, "    %s;\n", rc); free(rc); }
    }
    if (!depth_reg) fputs("    ro_depth_leave();\n", g_em->out);
    if (!is_void) fputs("    return __ret_val;\n", g_em->out);
    else fputs("    return;\n", g_em->out);
    if (is_result) {
        fputs("__cleanup_err:\n", g_em->out);
        if (depth_reg) fputs("    if (__defers) { ro_depth = __ro_depth; ro_run_defers(&__defers); }\n", g_em->out);
        else fputs("    ro_run_defers(&__defers);\n", g_em->out);
        em_lambda_cell_writebacks(fn);
        for (int i = g_em->owned_count - 1; i >= 0; i--) {
            char *rc = em_owned_release_call(i);
            if (rc) { fprintf(g_em->out, "    %s;\n", rc); free(rc); }
        }
        if (!depth_reg) fputs("    ro_depth_leave();\n", g_em->out);
        fprintf(g_em->out, "    return (struct %s){ .ok = 0, .kind = __prop_kind, .message = __prop_msg };\n",
                em_result_struct_name(ret));
    }
    fputs("}\n\n", g_em->out);
    if (depth_reg) {
        /* Public wrapper: syncs the global depth (saved/restored so a
         * stale value left by impl-internal syncs is undone), then
         * calls the impl with depth in a register. */
        fprintf(g_em->out, "static %s ", em_ctype(ret));
        em_fn_cname(fn->name, g_em->out);
        fputc('(', g_em->out);
        if (fn->param_count == 0) fputs("void", g_em->out);
        for (int i = 0; i < fn->param_count; i++)
            fprintf(g_em->out, "%s%s v_%s", i ? ", " : "",
                    em_ctype(fn->param_types[i]), fn->param_names[i]);
        fputs(") {\n", g_em->out);
        fprintf(g_em->out, "    int64_t __saved_depth = ro_depth;\n");
        fprintf(g_em->out, "    ro_depth_enter(\"%s\");\n", fn->name);
        if (!is_void) fprintf(g_em->out, "    %s __wres = ", em_ctype(ret));
        em_fn_cname_impl(fn->name, g_em->out);
        fputs("(ro_depth", g_em->out);
        for (int i = 0; i < fn->param_count; i++)
            fprintf(g_em->out, ", v_%s", fn->param_names[i]);
        fputs(");\n", g_em->out);
        fputs("    ro_depth = __saved_depth;\n", g_em->out);
        if (!is_void) fputs("    return __wres;\n", g_em->out);
        fputs("}\n\n", g_em->out);
    }
    g_em->cur_depth_reg = saved_depth_reg;
    em_var_pop_scope();
    g_em->indent = 0;
    g_em->cur_ret_type = NULL;
    g_em->cur_is_result = 0;
}

static void em_prototype(FuncDef *fn) {
    if (fn->type_param_count > 0) return;   /* generic template (B10) */
    if (fn->is_method && fn->class_name) {
        ClassDef *ocd = find_class(fn->class_name);
        if (ocd && classdef_is_template(ocd)) return;
    }
    const char *ret = fn->ret_type ? fn->ret_type : "void";
    /* Emit all referenced structs BEFORE printing the signature:
     * struct emission may lazily write prototypes into this stream. */
    em_emit_struct_for(ret);
    for (int i = 0; i < fn->param_count; i++) em_emit_struct_for(fn->param_types[i]);
    if (fn->is_method) em_emit_struct_for(fn->class_name);
    fprintf(g_em->out, "static %s ", em_ctype(ret));
    em_fn_cname(fn->name, g_em->out);
    fputc('(', g_em->out);
    int first = 1;
    if (em_is_lambda_name(fn->name)) {
        fputs("void *", g_em->out);
        first = 0;
    }
    if (fn->is_method) {
        fprintf(g_em->out, "struct %s *v_self", em_class_cname(fn->class_name));
        first = 0;
    }
    for (int i = 0; i < fn->param_count; i++) {
        fprintf(g_em->out, "%s%s", first ? "" : ", ", em_ctype(fn->param_types[i]));
        first = 0;
    }
    if (first) fputs("void", g_em->out);
    fputs(");\n", g_em->out);
    if (em_is_plain_depth_fn(fn)) {
        fprintf(g_em->out, "static %s ", em_ctype(ret));
        em_fn_cname_impl(fn->name, g_em->out);
        fputs("(int64_t", g_em->out);
        for (int i = 0; i < fn->param_count; i++)
            fprintf(g_em->out, ", %s", em_ctype(fn->param_types[i]));
        fputs(");\n", g_em->out);
    }
}

/* Virtual dispatchers (B8): for each declared type T (class or
 * interface) and each method m visible on T, emit
 *   ro_disp_<T>_<m>(void *recv, args...) {
 *       switch on ((struct hdr*)recv)->klass: call most-derived impl
 *   }
 * The receiver header is { refcount, klass } -- the first two fields
 * of every class struct. `super` calls use ro_disp_super_<Parent>_<m>
 * which starts the search one level up (handled by emitting the
 * dispatcher for the parent declared type). */
static void em_dispatchers_for_declared(const char *decl_name, int is_iface) {
    if (!is_iface) {
        ClassDef *dcd = find_class(decl_name);
        if (dcd && classdef_is_template(dcd)) return;   /* B10 template */
    } else {
        InterfaceDef *did = find_iface(decl_name);
        if (did && did->type_param_count > 0) return;   /* generic iface template */
    }
    /* collect method names visible on decl_name */
    char **mnames = NULL;
    int nm = 0, mcap = 0;
    char **mrets = NULL;
    int *mcounts = NULL;
    if (is_iface) {
        InterfaceDef *id = find_iface(decl_name);
        if (!id) return;
        for (int i = 0; i < id->method_count; i++) {
            if (nm >= mcap) { mcap = mcap ? mcap * 2 : 8;
                mnames = xrealloc(mnames, (size_t)mcap * sizeof(char *));
                mrets = xrealloc(mrets, (size_t)mcap * sizeof(char *));
                mcounts = xrealloc(mcounts, (size_t)mcap * sizeof(int)); }
            mnames[nm] = id->methods[i].name;
            mrets[nm] = id->methods[i].ret_type ? id->methods[i].ret_type : "void";
            mcounts[nm] = id->methods[i].param_count;
            nm++;
        }
    } else {
        /* all methods in the chain of decl_name */
        const char *cur = decl_name;
        int guard = 0;
        while (cur && guard++ < 64) {
            ClassDef *cd = find_class(cur);
            if (!cd) break;
            for (int i = 0; i < g_prog->func_count; i++) {
                FuncDef *fn = &g_prog->funcs[i];
                if (!fn->is_method || !fn->class_name || strcmp(fn->class_name, cur) != 0 ||
                    fn->type_param_count > 0) continue;
                const char *mn = fn->name + strlen(cur) + 1;
                int dup = 0;
                for (int j = 0; j < nm; j++) if (strcmp(mnames[j], mn) == 0) dup = 1;
                if (dup) continue;
                if (nm >= mcap) { mcap = mcap ? mcap * 2 : 8;
                    mnames = xrealloc(mnames, (size_t)mcap * sizeof(char *));
                    mrets = xrealloc(mrets, (size_t)mcap * sizeof(char *));
                    mcounts = xrealloc(mcounts, (size_t)mcap * sizeof(int)); }
                mnames[nm] = (char *)mn;
                mrets[nm] = fn->ret_type ? fn->ret_type : "void";
                mcounts[nm] = fn->param_count;
                nm++;
            }
            cur = cd->parent_name;
        }
        /* + interface methods of decl and ancestors */
        cur = decl_name; guard = 0;
        while (cur && guard++ < 64) {
            ClassDef *cd = find_class(cur);
            if (!cd) break;
            for (int ii = 0; ii < cd->iface_count; ii++) {
                InterfaceDef *id = find_iface(cd->interfaces[ii]);
                if (!id) continue;
                for (int i = 0; i < id->method_count; i++) {
                    int dup = 0;
                    for (int j = 0; j < nm; j++) if (strcmp(mnames[j], id->methods[i].name) == 0) dup = 1;
                    if (dup) continue;
                    if (nm >= mcap) { mcap = mcap ? mcap * 2 : 8;
                        mnames = xrealloc(mnames, (size_t)mcap * sizeof(char *));
                        mrets = xrealloc(mrets, (size_t)mcap * sizeof(char *));
                        mcounts = xrealloc(mcounts, (size_t)mcap * sizeof(int)); }
                    mnames[nm] = id->methods[i].name;
                    mrets[nm] = id->methods[i].ret_type ? id->methods[i].ret_type : "void";
                    mcounts[nm] = id->methods[i].param_count;
                    nm++;
                }
            }
            cur = cd->parent_name;
        }
    }
    for (int mi = 0; mi < nm; mi++) {
        const char *mn = mnames[mi];
        const char *ret = mrets[mi];
        /* find a representative FuncDef for param types */
        FuncDef *rep = NULL;
        if (!is_iface) rep = find_method_virtual(decl_name, NULL, mn);
        for (int pass = 0; pass < 2 && !rep; pass++) {
            for (int i = 0; i < g_prog->func_count; i++) {
                FuncDef *fn = &g_prog->funcs[i];
                if (!fn->is_method || !fn->class_name || fn->type_param_count > 0) continue;
                if (strcmp(fn->name + strlen(fn->class_name) + 1, mn) != 0) continue;
                ClassDef *ocd = find_class(fn->class_name);
                if (!ocd || classdef_is_template(ocd)) continue;
                if (pass == 0) { if (strcmp(fn->class_name, decl_name) == 0) { rep = fn; break; } }
                else if (class_is_subtype(ocd, decl_name)) { rep = fn; break; }
            }
        }
        /* prototype */
        fprintf(g_em->out, "static %s ro_disp_%s_%s(void *recv", em_ctype(ret), em_type_suffix(decl_name), em_type_suffix(mn));
        for (int pi = 0; pi < mcounts[mi]; pi++) {
            const char *pt = rep ? rep->param_types[pi] : "unknown";
            fprintf(g_em->out, ", %s a%d", em_ctype(pt), pi);
        }
        fputs(");\n", g_em->out);
    }
    free(mnames); free(mrets); free(mcounts);
}

static void em_dispatchers(void) {
    /* prototypes first (into proto stream via caller switching) */
    for (int i = 0; i < g_prog->class_count; i++)
        if (!classdef_is_template(&g_prog->classes[i]))
            em_dispatchers_for_declared(g_prog->classes[i].name, 0);
    for (int i = 0; i < g_prog->iface_count; i++)
        em_dispatchers_for_declared(g_prog->ifaces[i].name, 1);
}

/* Definitions: emitted into the body stream after all functions. */
static void em_dispatcher_defs_for_declared(const char *decl_name, int is_iface) {
    if (!is_iface) {
        ClassDef *dcd = find_class(decl_name);
        if (dcd && classdef_is_template(dcd)) return;   /* B10 template */
    } else {
        InterfaceDef *did = find_iface(decl_name);
        if (did && did->type_param_count > 0) return;   /* generic iface template */
    }
    /* Re-derive the method list (same order as prototypes). */
    char **mnames = NULL;
    int nm = 0, mcap = 0;
    const char *cur = decl_name;
    int guard = 0;
    while (cur && guard++ < 64) {
        ClassDef *cd = find_class(cur);
        if (!cd) break;
        for (int i = 0; i < g_prog->func_count; i++) {
            FuncDef *fn = &g_prog->funcs[i];
            if (!fn->is_method || !fn->class_name || strcmp(fn->class_name, cur) != 0 ||
                    fn->type_param_count > 0) continue;
            const char *mn = fn->name + strlen(cur) + 1;
            int dup = 0;
            for (int j = 0; j < nm; j++) if (strcmp(mnames[j], mn) == 0) dup = 1;
            if (!dup) {
                if (nm >= mcap) {
                    mcap = mcap ? mcap * 2 : 8;
                    mnames = xrealloc(mnames, (size_t)mcap * sizeof(char *));
                }
                mnames[nm++] = (char *)mn;
            }
        }
        cur = cd->parent_name;
    }
    if (is_iface) {
        InterfaceDef *id = find_iface(decl_name);
        if (id) for (int i = 0; i < id->method_count; i++) {
            int dup = 0;
            for (int j = 0; j < nm; j++) if (strcmp(mnames[j], id->methods[i].name) == 0) dup = 1;
            if (!dup) {
                if (nm >= mcap) { mcap = mcap ? mcap * 2 : 8; mnames = xrealloc(mnames, (size_t)mcap * sizeof(char *)); }
                mnames[nm++] = id->methods[i].name;
            }
        }
    }
    for (int mi = 0; mi < nm; mi++) {
        const char *mn = mnames[mi];
        FuncDef *rep = NULL;
        if (!is_iface) rep = find_method_virtual(decl_name, NULL, mn);
        for (int pass = 0; pass < 2 && !rep; pass++) {
            for (int i = 0; i < g_prog->func_count; i++) {
                FuncDef *fn = &g_prog->funcs[i];
                if (!fn->is_method || !fn->class_name || fn->type_param_count > 0) continue;
                if (strcmp(fn->name + strlen(fn->class_name) + 1, mn) != 0) continue;
                ClassDef *ocd = find_class(fn->class_name);
                if (!ocd || classdef_is_template(ocd)) continue;
                if (pass == 0) { if (strcmp(fn->class_name, decl_name) == 0) { rep = fn; break; } }
                else if (class_is_subtype(ocd, decl_name)) { rep = fn; break; }
            }
        }
        const char *ret = rep ? (rep->ret_type ? rep->ret_type : "void") : "void";
        int pc = rep ? rep->param_count : 0;
        /* interface fallback signature if no impl found on decl chain */
        if (!rep) {
            InterfaceDef *id = find_iface(decl_name);
            if (id) for (int i = 0; i < id->method_count; i++)
                if (strcmp(id->methods[i].name, mn) == 0) {
                    ret = id->methods[i].ret_type ? id->methods[i].ret_type : "void";
                    pc = id->methods[i].param_count;
                    break;
                }
        }
        fprintf(g_em->out, "static %s ro_disp_%s_%s(void *recv", em_ctype(ret), em_type_suffix(decl_name), em_type_suffix(mn));
        for (int pi = 0; pi < pc; pi++) {
            const char *pt = rep ? rep->param_types[pi] : "unknown";
            fprintf(g_em->out, ", %s a%d", em_ctype(pt), pi);
        }
        fprintf(g_em->out, ") {\n    const char *__k = ((const struct { int64_t refcount; const char *klass; } *)recv)->klass;\n");
        /* one case per class in the declared type's subtype set:
         * every class C with class_is_subtype(C, decl) (or C==decl for
         * interfaces), that has an impl visible from C. */
        for (int ci = 0; ci < g_prog->class_count; ci++) {
            ClassDef *cand = &g_prog->classes[ci];
            if (!class_is_subtype(cand, decl_name)) continue;
            FuncDef *impl = find_method_virtual(cand->name, NULL, mn);
            if (!impl) continue;
            /* Call the *resolving* class's implementation (inherited
             * methods live on the ancestor that defines them). */
            fprintf(g_em->out, "    if (strcmp(__k, \"%s\") == 0) ", cand->name);
            fputs("return ", g_em->out);
            fprintf(g_em->out, "ro_m_%s_%s((struct %s *)recv", em_type_suffix(impl->class_name), em_type_suffix(mn), em_class_cname(impl->class_name));
            for (int pi = 0; pi < pc; pi++)
                fprintf(g_em->out, ", a%d", pi);
            fputs(");\n", g_em->out);
        }
        if (strcmp(ret, "void") != 0) {
            /* unreachable fallback: zero value */
            const char *zct = em_ctype(ret);
            if (strchr(zct, '*')) fprintf(g_em->out, "    return NULL;\n");
            else fprintf(g_em->out, "    return (%s){0};\n", zct);
        } else {
            fputs("    return;\n", g_em->out);
        }
        fputs("}\n", g_em->out);
    }
    free(mnames);
}

/* Super-dispatchers: ro_disp_super_<Parent>_<m>(recv, ...) calls the
 * implementation found starting at <Parent> (skipping overrides in
 * subclasses of Parent). Emitted for every class that has a parent. */
static void em_super_dispatchers(void) {
    for (int ci = 0; ci < g_prog->class_count; ci++) {
        ClassDef *cd = &g_prog->classes[ci];
        if (!cd->parent_name) continue;
        /* once per distinct parent */
        int dup_parent = 0;
        for (int pj = 0; pj < ci; pj++)
            if (g_prog->classes[pj].parent_name &&
                strcmp(g_prog->classes[pj].parent_name, cd->parent_name) == 0) dup_parent = 1;
        if (dup_parent) continue;
        const char *par = cd->parent_name;
        {
            ClassDef *parcd = find_class(par);
            if (parcd && classdef_is_template(parcd)) continue;
        }
        /* every method visible from the parent */
        char **mnames = NULL;
        int nm = 0, mcap = 0;
        const char *cur = par;
        int guard = 0;
        while (cur && guard++ < 64) {
            ClassDef *ccd = find_class(cur);
            if (!ccd) break;
            for (int i = 0; i < g_prog->func_count; i++) {
                FuncDef *fn = &g_prog->funcs[i];
                if (!fn->is_method || !fn->class_name || strcmp(fn->class_name, cur) != 0 ||
                    fn->type_param_count > 0) continue;
                const char *mn = fn->name + strlen(cur) + 1;
                int dup = 0;
                for (int j = 0; j < nm; j++) if (strcmp(mnames[j], mn) == 0) dup = 1;
                if (!dup) {
                    if (nm >= mcap) { mcap = mcap ? mcap * 2 : 8; mnames = xrealloc(mnames, (size_t)mcap * sizeof(char *)); }
                    mnames[nm++] = (char *)mn;
                }
            }
            cur = ccd->parent_name;
        }
        for (int mi = 0; mi < nm; mi++) {
            FuncDef *impl = find_method_virtual(par, par, mnames[mi]);
            if (!impl) continue;
            const char *ret = impl->ret_type ? impl->ret_type : "void";
            fprintf(g_em->out, "static %s ro_disp_super_%s_%s(void *recv", em_ctype(ret), em_type_suffix(par), em_type_suffix(mnames[mi]));
            for (int pi = 0; pi < impl->param_count; pi++)
                fprintf(g_em->out, ", %s a%d", em_ctype(impl->param_types[pi]), pi);
            fprintf(g_em->out, ") {\n    %sro_m_%s_%s((struct %s *)recv",
                    strcmp(ret, "void") == 0 ? "" : "return ", em_type_suffix(impl->class_name), em_type_suffix(mnames[mi]), em_class_cname(impl->class_name));
            for (int pi = 0; pi < impl->param_count; pi++)
                fprintf(g_em->out, ", a%d", pi);
            fputs(");\n}\n", g_em->out);
        }
        free(mnames);
    }
}

static void em_ctor_prototype(ClassDef *cd) {
    if (classdef_is_template(cd)) return;
    em_emit_struct_for(cd->name);
    FieldDef **allf = NULL;
    int nallf = class_all_fields(cd, &allf);
    fprintf(g_em->out, "static struct %s *ro_ctor_%s(", em_class_cname(cd->name),
            em_type_suffix(cd->name));
    for (int i = 0; i < nallf; i++)
        fprintf(g_em->out, "%s%s", i ? ", " : "", em_ctype(allf[i]->decl_type));
    if (nallf == 0) fputs("void", g_em->out);
    fputs(");\n", g_em->out);
    free(allf);
}

static void em_ctor_definition(ClassDef *cd) {
    if (classdef_is_template(cd)) return;
    em_emit_struct_for(cd->name);
    FieldDef **allf = NULL;
    int nallf = class_all_fields(cd, &allf);
    fprintf(g_em->out, "static struct %s *ro_ctor_%s(", em_class_cname(cd->name),
            em_type_suffix(cd->name));
    for (int i = 0; i < nallf; i++)
        fprintf(g_em->out, "%s%s v_a%d", i ? ", " : "", em_ctype(allf[i]->decl_type), i);
    if (nallf == 0) fputs("void", g_em->out);
    fprintf(g_em->out, ") {\n    struct %s *__o = xmalloc(sizeof(struct %s));\n    __o->refcount = 1;\n    __o->klass = \"%s\";\n",
            em_class_cname(cd->name), em_class_cname(cd->name), cd->name);
    for (int i = 0; i < nallf; i++)
        fprintf(g_em->out, "    __o->f_%s = v_a%d;\n", allf[i]->name, i);
    fprintf(g_em->out, "    return __o;\n}\n");
    free(allf);
}

static GenDisp *em_gdisp_ensure(const char *decl, const char *method, int is_super,
                                FuncDef *tmpl, char **args, int nargs) {
    StrBuf kb = {0};
    sb_puts(&kb, decl);
    sb_putc(&kb, '.');
    sb_puts(&kb, method);
    sb_putc(&kb, '<');
    for (int i = 0; i < nargs; i++) {
        if (i) sb_putc(&kb, ',');
        sb_puts(&kb, args[i]);
    }
    sb_putc(&kb, '>');
    if (is_super) sb_puts(&kb, "!super");
    char *key = kb.buf ? kb.buf : xstrdup("");
    for (int i = 0; i < g_gdisp_count; i++) {
        if (strcmp(g_gdisps[i].key, key) == 0) {
            free(key);
            return &g_gdisps[i];
        }
    }
    if (g_gdisp_count >= g_gdisp_cap) {
        g_gdisp_cap = g_gdisp_cap ? g_gdisp_cap * 2 : 16;
        g_gdisps = xrealloc(g_gdisps, (size_t)g_gdisp_cap * sizeof(GenDisp));
    }
    GenDisp *gd = &g_gdisps[g_gdisp_count++];
    memset(gd, 0, sizeof *gd);
    gd->key = key;
    gd->decl = xstrdup(decl);
    gd->method = xstrdup(method);
    gd->is_super = is_super;
    gd->nargs = nargs;
    gd->args = xmalloc(sizeof(char *) * (size_t)(nargs > 0 ? nargs : 1));
    for (int i = 0; i < nargs; i++) gd->args[i] = xstrdup(args[i]);
    {
        char *suf = em_type_suffix(key);
        gd->cname = xmalloc(strlen(suf) + 12);
        sprintf(gd->cname, "ro_gdisp_%s", suf);
        free(suf);
    }
    FuncDef *rep = instantiate_func_with_args(tmpl, args, nargs);
    em_ensure_func_prototype(rep);
    gd->ret = xstrdup(rep && rep->ret_type ? rep->ret_type : "void");
    gd->param_count = rep ? rep->param_count : 0;
    gd->param_types = xmalloc(sizeof(char *) * (size_t)(gd->param_count > 0 ? gd->param_count : 1));
    for (int i = 0; i < gd->param_count; i++)
        gd->param_types[i] = xstrdup(rep->param_types[i]);
    /* Pre-instantiate candidate impls so the bodies loop emits them. */
    for (int ci = 0; ci < g_prog->class_count; ci++) {
        ClassDef *cand = &g_prog->classes[ci];
        if (classdef_is_template(cand)) continue;
        if (!class_is_subtype(cand, decl)) continue;
        FuncDef *impl = find_method_virtual(cand->name, is_super ? decl : NULL, method);
        if (!impl) continue;
        if (impl->type_param_count > 0) {
            FuncDef *cl = instantiate_func_with_args(impl, args, nargs);
            em_ensure_func_prototype(cl);
        } else {
            em_ensure_func_prototype(impl);
        }
    }
    {
        FILE *prev = em_switch(g_em->f_proto);
        fprintf(g_em->out, "static %s %s(void *recv", em_ctype(gd->ret), gd->cname);
        for (int i = 0; i < gd->param_count; i++)
            fprintf(g_em->out, ", %s", em_ctype(gd->param_types[i]));
        fputs(");\n", g_em->out);
        g_em->out = prev;
    }
    return gd;
}

static void em_emit_generic_method_call(Expr *e, const char *bt, const char *decl,
                                        int is_super, FuncDef *tmpl,
                                        char **args, int nargs) {
    GenDisp *gd = em_gdisp_ensure(decl, e->name, is_super, tmpl, args, nargs);
    int base = em_tmp();
    int grel_recv = em_is_owned_type(bt) && em_produces_owned(e->left);
    char **geff = xmalloc(sizeof(char *) * (size_t)(e->argc > 0 ? e->argc : 1));
    int *grelf = xmalloc(sizeof(int) * (size_t)(e->argc > 0 ? e->argc : 1));
    int gnrel = grel_recv ? 1 : 0;
    int gisvoid = strcmp(gd->ret, "void") == 0;
    for (int i = 0; i < e->argc; i++) {
        const char *pt = i < gd->param_count ? gd->param_types[i] : NULL;
        char *at = em_infer_type(e->args[i]);
        geff[i] = xstrdup(pt ? pt : at);
        grelf[i] = em_arg_temp_released(pt, e->args[i]);
        if (grelf[i]) gnrel++;
        free(at);
    }
    fputs("({ ", g_em->out);
    fprintf(g_em->out, "%s __recv%d = ", em_ctype(bt), base);
    em_expr(e->left, bt);
    for (int i = 0; i < e->argc; i++) {
        const char *pt = i < gd->param_count ? gd->param_types[i] : NULL;
        em_emit_struct_for(geff[i]);
        fprintf(g_em->out, "; %s __a%d_%d = ", em_ctype(geff[i]), base, i);
        em_expr(e->args[i], pt);
    }
    fputs("; ", g_em->out);
    em_depth_sync();
    if (gnrel && !gisvoid) fprintf(g_em->out, "%s __res%d = ", em_ctype(gd->ret), base);
    fprintf(g_em->out, "%s((void *)__recv%d", gd->cname, base);
    for (int i = 0; i < e->argc; i++)
        fprintf(g_em->out, ", __a%d_%d", base, i);
    fputs("); ", g_em->out);
    if (gnrel) {
        char tb[64];
        if (grel_recv) {
            snprintf(tb, sizeof tb, "__recv%d", base);
            em_emit_temp_release(bt, tb);
        }
        for (int i = 0; i < e->argc; i++) {
            if (!grelf[i]) continue;
            snprintf(tb, sizeof tb, "__a%d_%d", base, i);
            em_emit_temp_release(geff[i], tb);
        }
        if (!gisvoid) fprintf(g_em->out, "__res%d; })", base);
        else fputs("(void)0; })", g_em->out);
    } else {
        fputs("})", g_em->out);
    }
    for (int i = 0; i < e->argc; i++) free(geff[i]);
    free(geff);
    free(grelf);
}

static void em_generic_dispatchers(void) {
    for (int gi = 0; gi < g_gdisp_count; gi++) {
        GenDisp *gd = &g_gdisps[gi];
        fprintf(g_em->out, "static %s %s(void *recv", em_ctype(gd->ret), gd->cname);
        for (int i = 0; i < gd->param_count; i++)
            fprintf(g_em->out, ", %s a%d", em_ctype(gd->param_types[i]), i);
        fprintf(g_em->out, ") {\n    const char *__k = ((const struct { int64_t refcount; const char *klass; } *)recv)->klass;\n");
        for (int ci = 0; ci < g_prog->class_count; ci++) {
            ClassDef *cand = &g_prog->classes[ci];
            if (classdef_is_template(cand)) continue;
            if (!class_is_subtype(cand, gd->decl)) continue;
            FuncDef *impl = find_method_virtual(cand->name,
                                                gd->is_super ? gd->decl : NULL,
                                                gd->method);
            if (!impl) continue;
            FuncDef *clone = impl;
            if (impl->type_param_count > 0) {
                char *cn = generic_canonical_name(impl->name, gd->args, gd->nargs);
                clone = find_function(cn);
                free(cn);
                if (!clone) continue;
            }
            fprintf(g_em->out, "    if (strcmp(__k, \"%s\") == 0) return ", cand->name);
            em_fn_cname(clone->name, g_em->out);
            fprintf(g_em->out, "((struct %s *)recv", em_class_cname(clone->class_name));
            for (int pi = 0; pi < gd->param_count; pi++)
                fprintf(g_em->out, ", a%d", pi);
            fputs(");\n", g_em->out);
        }
        if (strcmp(gd->ret, "void") != 0) {
            const char *zct = em_ctype(gd->ret);
            if (strchr(zct, '*')) fprintf(g_em->out, "    return NULL;\n");
            else fprintf(g_em->out, "    return (%s){0};\n", zct);
        } else {
            fputs("    return;\n", g_em->out);
        }
        fputs("}\n", g_em->out);
    }
}

/* Super-dispatcher prototypes for one parent type (into current stream). */
static void em_super_protos_for_parent(const char *par) {
    ClassDef *parcd = find_class(par);
    if (parcd && classdef_is_template(parcd)) return;
    char **mnames = NULL;
    int nm = 0, mcap = 0;
    const char *cur = par;
    int guard = 0;
    while (cur && guard++ < 64) {
        ClassDef *ccd = find_class(cur);
        if (!ccd) break;
        for (int i = 0; i < g_prog->func_count; i++) {
            FuncDef *fn = &g_prog->funcs[i];
            if (!fn->is_method || !fn->class_name || strcmp(fn->class_name, cur) != 0 ||
                    fn->type_param_count > 0) continue;
            const char *mn = fn->name + strlen(cur) + 1;
            int dup = 0;
            for (int j = 0; j < nm; j++) if (strcmp(mnames[j], mn) == 0) dup = 1;
            if (!dup) {
                if (nm >= mcap) { mcap = mcap ? mcap * 2 : 8; mnames = xrealloc(mnames, (size_t)mcap * sizeof(char *)); }
                mnames[nm++] = (char *)mn;
            }
        }
        cur = ccd->parent_name;
    }
    for (int mi = 0; mi < nm; mi++) {
        FuncDef *impl = find_method_virtual(par, par, mnames[mi]);
        if (!impl) continue;
        const char *ret = impl->ret_type ? impl->ret_type : "void";
        fprintf(g_em->out, "static %s ro_disp_super_%s_%s(void *recv", em_ctype(ret), em_type_suffix(par), em_type_suffix(mnames[mi]));
        for (int pi = 0; pi < impl->param_count; pi++)
            fprintf(g_em->out, ", %s", em_ctype(impl->param_types[pi]));
        fputs(");\n", g_em->out);
    }
    free(mnames);
}

/* Lazily emit ctor + dispatcher prototypes for a class clone that
 * codegen instantiated after the proto pass (B10 safety net; the
 * checker normally creates every clone first). */
static void em_ensure_class_protos(ClassDef *cd) {
    if (!cd || classdef_is_template(cd)) return;
    char key[1200];
    snprintf(key, sizeof key, "emclassprotos_%s", em_class_cname(cd->name));
    if (em_struct_seen(key)) return;
    em_struct_mark(key);
    FILE *prev = em_switch(g_em->f_proto);
    em_ctor_prototype(cd);
    em_dispatchers_for_declared(cd->name, 0);
    if (cd->parent_name) em_super_protos_for_parent(cd->parent_name);
    g_em->out = prev;
}

/* Global declarations collected from top-level ST_LET statements. */
typedef struct { char *name; char *type; char *gen_origin; } GlobDecl;
static GlobDecl *g_globdecls;
static int g_globdecl_count, g_globdecl_cap;

static void em_collect_globals(Program *prog) {
    em_var_push_scope();   /* mark 0: globals (never popped) */
    for (int i = 0; i < prog->top_count; i++) {
        Stmt *s = prog->top[i];
        if (s->kind == ST_CONC_OP) {
            const char *ctype_name = NULL;
            switch (s->conc_op) {
                case CONC_SHARED_DECL: ctype_name = "shared"; break;
                case CONC_MAKE_LOCK: ctype_name = "lock"; break;
                case CONC_MAKE_EVENT: ctype_name = "event"; break;
                case CONC_MAKE_SEMAPHORE: ctype_name = "semaphore"; break;
                case CONC_MAKE_CONDITION: ctype_name = "condition"; break;
                case CONC_MAKE_BARRIER: ctype_name = "barrier"; break;
                case CONC_MAKE_QUEUE: ctype_name = "queue"; break;
                case CONC_LAUNCH: ctype_name = "job"; break;
                default: break;
            }
            if (ctype_name) {
                if (g_globdecl_count >= g_globdecl_cap) {
                    g_globdecl_cap = g_globdecl_cap ? g_globdecl_cap * 2 : 32;
                    g_globdecls = xrealloc(g_globdecls, (size_t)g_globdecl_cap * sizeof(GlobDecl));
                }
                g_globdecls[g_globdecl_count].name = xstrdup(s->name);
                g_globdecls[g_globdecl_count].type = xstrdup(ctype_name);
                g_globdecls[g_globdecl_count].gen_origin = NULL;
                g_globdecl_count++;
                em_var_declare_mut(s->name, ctype_name, 1);
                if (s->conc_op == CONC_LAUNCH && s->expr) {
                    FuncDef *lfn = find_function(s->expr->name);
                    em_var_mark_job(s->name, lfn && lfn->ret_type ? lfn->ret_type : "void",
                                    s->conc_kind);
                }
            }
            continue;
        }
        if (s->kind != ST_LET) continue;
        const char *decl = s->decl_type;
        char *inferred = NULL;
        if (!decl) { inferred = em_infer_type(s->expr); decl = inferred; }
        const char *gorig = NULL;
        if (s->expr && s->expr->kind == EX_CLOSURE) {
            FuncDef *glf = find_function(s->expr->name);
            if (glf && glf->type_param_count > 0) gorig = glf->name;
        } else if (s->expr && s->expr->kind == EX_VAR) {
            gorig = em_var_gen_origin(s->expr->name);
        }
        if (gorig) em_emit_gencl_struct(gorig);
        else em_emit_struct_for(decl);
        if (g_globdecl_count >= g_globdecl_cap) {
            g_globdecl_cap = g_globdecl_cap ? g_globdecl_cap * 2 : 32;
            g_globdecls = xrealloc(g_globdecls, (size_t)g_globdecl_cap * sizeof(GlobDecl));
        }
        g_globdecls[g_globdecl_count].name = xstrdup(s->name);
        g_globdecls[g_globdecl_count].type = xstrdup(decl);
        g_globdecls[g_globdecl_count].gen_origin = gorig ? xstrdup(gorig) : NULL;
        g_globdecl_count++;
        em_var_declare_mut(s->name, decl, s->is_mutable);
        if (gorig) em_var_set_gen_origin(s->name, gorig);
        if (inferred) free(inferred);
    }
    g_globals_saved_count = g_em->var_count;
}

static void em_globals_init(Program *prog) {
    g_em_hoisted_count = 0;
    g_em_hoisted_done_count = 0;
    /* env currently holds only globals */
    fprintf(g_em->out, "static void ro_globals_init(void) {\n");
    g_em->indent = 1;
    g_em->in_globinit = 1;
    for (int i = 0; i < prog->top_count; i++) {
        Stmt *s = prog->top[i];
        if (s->kind == ST_LET) {
            const char *t = em_var_type(s->name);
            em_ind(g_em->indent);
            fprintf(g_em->out, "v_%s = ", s->name);
            {
                const char *save_hint = g_em_expected;
                g_em_expected = t;
                em_expr(s->expr, t ? t : "unknown");
                g_em_expected = save_hint;
            }
            fputs(";\n", g_em->out);
            /* Alias initializer: the global takes its own reference. */
            if (t && em_is_owned_type(t) && s->expr &&
                ((s->expr->kind == EX_VAR || s->expr->kind == EX_FIELD ||
                 s->expr->kind == EX_INDEX || s->expr->kind == EX_TRY || s->expr->kind == EX_METHOD) && !em_produces_owned(s->expr))) {
                char eb[600];
                snprintf(eb, sizeof eb, "v_%s", s->name);
                char *rc = em_retain_call(t, eb);
                if (rc) { em_ind(g_em->indent); fprintf(g_em->out, "%s;\n", rc); free(rc); }
            }
        } else {
            em_stmt(s);
        }
    }
    fputs("}\n", g_em->out);
    g_em->indent = 0;
    g_em->in_globinit = 0;
}

/* ------------------------------------------------------------------ */
/* Runtime prelude (generated C)                                       */
/* ------------------------------------------------------------------ */

static const char EM_WIRELESS_PRELUDE[] =
"static int ro_wireless_kind;\n"
"static char ro_wireless_ssid_buf[256];\n"
"#ifdef _WIN32\n"
"#define popen _popen\n"
"#define pclose _pclose\n"
"#endif\n"
"#ifdef _WIN32\n"
"static int ro_wireless_run(char *const argv[]) { (void)argv; return 127; }\n"
"#else\n"
"static int ro_wireless_run(char *const argv[]) {\n"
"    pid_t pid = fork();\n"
"    if (pid == 0) { execvp(argv[0], argv); _exit(127); }\n"
"    if (pid < 0) return 127;\n"
"    int st = 0;\n"
"    while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) return 127;\n"
"    if (WIFEXITED(st)) return WEXITSTATUS(st);\n"
"    if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);\n"
"    return 127;\n"
"}\n"
"#endif\n"
"static int ro_wireless_name_ok(const char *name, size_t max_bytes) {\n"
"    if (!name) return 0;\n"
"    size_t len = strlen(name);\n"
"    if (len == 0 || len > max_bytes) return 0;\n"
"    for (size_t i = 0; i < len; i++) { unsigned char c = (unsigned char)name[i]; if (c < 0x20 || c == 0x7f) return 0; }\n"
"    return 1;\n"
"}\n"
"static int ro_name_and_start_wifi(const char *name) {\n"
"    if (!ro_wireless_name_ok(name, 32)) { fprintf(stderr, \"name_and_start_wifi: invalid name '%s' (1-32 bytes, no control characters)\\n\", name ? name : \"\"); return 0; }\n"
"    ro_wireless_kind = 1; snprintf(ro_wireless_ssid_buf, sizeof ro_wireless_ssid_buf, \"%s\", name);\n"
"#if defined(__linux__)\n"
"    char *del[] = {\"nmcli\", \"connection\", \"delete\", \"id\", \"rolang-hotspot\", NULL};\n"
"    char *add[] = {\"nmcli\", \"connection\", \"add\", \"type\", \"wifi\", \"con-name\", \"rolang-hotspot\", \"ssid\", (char *)name, \"mode\", \"ap\", \"ipv4.method\", \"shared\", \"ipv6.method\", \"disabled\", NULL};\n"
"    char *up[] = {\"nmcli\", \"connection\", \"up\", \"rolang-hotspot\", NULL};\n"
"    (void)ro_wireless_run(del);\n"
"    int ok = ro_wireless_run(add) == 0 && ro_wireless_run(up) == 0;\n"
"    if (!ok) fprintf(stderr, \"name_and_start_wifi: could not start hotspot '%s' (NetworkManager, a Wi-Fi adapter with AP mode, and permission to manage connections are required)\\n\", name);\n"
"    return ok;\n"
"#else\n"
"    fprintf(stderr, \"name_and_start_wifi: starting a Wi-Fi hotspot is only supported on Linux for now\\n\");\n"
"    (void)name;\n"
"    return 0;\n"
"#endif\n"
"}\n"
"static int ro_name_and_start_blues(const char *name) {\n"
"    if (!ro_wireless_name_ok(name, 248)) { fprintf(stderr, \"name_and_start_blues: invalid name '%s' (1-248 bytes, no control characters)\\n\", name ? name : \"\"); return 0; }\n"
"    ro_wireless_kind = 2;\n"
"#if defined(__linux__)\n"
"    char *power[] = {\"bluetoothctl\", \"power\", \"on\", NULL};\n"
"    char *alias[] = {\"bluetoothctl\", \"system-alias\", (char *)name, NULL};\n"
"    char *disc[] = {\"bluetoothctl\", \"discoverable\", \"on\", NULL};\n"
"    char *pair[] = {\"bluetoothctl\", \"pairable\", \"on\", NULL};\n"
"    int ok = ro_wireless_run(power) == 0 && ro_wireless_run(alias) == 0 && ro_wireless_run(disc) == 0 && ro_wireless_run(pair) == 0;\n"
"    if (!ok) fprintf(stderr, \"name_and_start_blues: could not start Bluetooth as '%s' (BlueZ and a Bluetooth adapter are required)\\n\", name);\n"
"    return ok;\n"
"#else\n"
"    fprintf(stderr, \"name_and_start_blues: starting Bluetooth is only supported on Linux for now\\n\");\n"
"    (void)name;\n"
"    return 0;\n"
"#endif\n"
"}\n"
"static char *ro_wireless_capture(const char *cmd) {\n"
"    FILE *f = popen(cmd, \"r\");\n"
"    if (!f) return xstrdup2(\"\");\n"
"    StrBuf sb = {0};\n"
"    char chunk[1024];\n"
"    size_t n;\n"
"    while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) {\n"
"        if (sb.len + n + 1 > sb.cap) {\n"
"            while (sb.len + n + 1 > sb.cap) sb.cap = sb.cap ? sb.cap * 2 : 256;\n"
"            sb.buf = xrealloc(sb.buf, sb.cap);\n"
"        }\n"
"        memcpy(sb.buf + sb.len, chunk, n);\n"
"        sb.len += n;\n"
"        sb.buf[sb.len] = '\\0';\n"
"    }\n"
"    pclose(f);\n"
"    return sb.buf ? sb.buf : xstrdup2(\"\");\n"
"}\n"
"static int ro_wireless_password_ok(const char *pw) {\n"
"    if (!pw || !pw[0]) return 1;\n"
"    size_t len = strlen(pw);\n"
"    if (len < 8 || len > 63) return 0;\n"
"    for (size_t i = 0; i < len; i++) {\n"
"        unsigned char c = (unsigned char)pw[i];\n"
"        if (c < 0x20 || c > 0x7e) return 0;\n"
"    }\n"
"    return 1;\n"
"}\n"
"static int ro_wifi_hotspot_active(void) {\n"
"#if defined(__linux__)\n"
"    char *out = ro_wireless_capture(\"nmcli -t -f NAME connection show --active 2>/dev/null\");\n"
"    int active = 0;\n"
"    const char *p = out;\n"
"    while (p && *p) {\n"
"        const char *eol = strchr(p, '\\n');\n"
"        size_t len = eol ? (size_t)(eol - p) : strlen(p);\n"
"        if (len == strlen(\"rolang-hotspot\") && strncmp(p, \"rolang-hotspot\", len) == 0) { active = 1; break; }\n"
"        p = eol ? eol + 1 : NULL;\n"
"    }\n"
"    free(out);\n"
"    return active;\n"
"#elif defined(__APPLE__)\n"
"    char *out = ro_wireless_capture(\"/usr/sbin/networksetup -getairportnetwork en0 2>/dev/null\");\n"
"    int active = strstr(out, \"Current Wi-Fi Network:\") != NULL && strstr(out, \"none\") == NULL &&\n"
"                 (!ro_wireless_ssid_buf[0] || strstr(out, ro_wireless_ssid_buf) != NULL);\n"
"    free(out);\n"
"    return active;\n"
"#elif defined(_WIN32)\n"
"    char *out = ro_wireless_capture(\"netsh wlan show hostednetwork\");\n"
"    int active = strstr(out, \"Started\") != NULL;\n"
"    free(out);\n"
"    return active;\n"
"#else\n"
"    return 0;\n"
"#endif\n"
"}\n"
"static int ro_start_wifi_hotspot(const char *name, const char *pw) {\n"
"    if (!ro_wireless_name_ok(name, 32)) { fprintf(stderr, \"start_wifi_hotspot: invalid name '%s' (1-32 bytes, no control characters)\\n\", name ? name : \"\"); return 0; }\n"
"    if (!ro_wireless_password_ok(pw)) { fprintf(stderr, \"start_wifi_hotspot: invalid password (empty for an open network, or 8-63 printable characters)\\n\"); return 0; }\n"
"    int ok = 0;\n"
"#if defined(__linux__)\n"
"    {\n"
"        char *del[] = {\"nmcli\", \"connection\", \"delete\", \"id\", \"rolang-hotspot\", NULL};\n"
"        (void)ro_wireless_run(del);\n"
"        char *add[32];\n"
"        int n = 0;\n"
"        add[n++] = \"nmcli\"; add[n++] = \"connection\"; add[n++] = \"add\";\n"
"        add[n++] = \"type\"; add[n++] = \"wifi\";\n"
"        add[n++] = \"con-name\"; add[n++] = \"rolang-hotspot\";\n"
"        add[n++] = \"ssid\"; add[n++] = (char *)name;\n"
"        add[n++] = \"mode\"; add[n++] = \"ap\";\n"
"        add[n++] = \"ipv4.method\"; add[n++] = \"shared\";\n"
"        add[n++] = \"ipv6.method\"; add[n++] = \"disabled\";\n"
"        if (pw && pw[0]) {\n"
"            add[n++] = \"wifi-sec.key-mgmt\"; add[n++] = \"wpa-psk\";\n"
"            add[n++] = \"wifi-sec.psk\"; add[n++] = (char *)pw;\n"
"        }\n"
"        add[n] = NULL;\n"
"        char *up[] = {\"nmcli\", \"connection\", \"up\", \"rolang-hotspot\", NULL};\n"
"        ok = ro_wireless_run(add) == 0 && ro_wireless_run(up) == 0;\n"
"        if (!ok) fprintf(stderr, \"start_wifi_hotspot: could not start hotspot '%s' (NetworkManager, a Wi-Fi adapter with AP mode, and permission to manage connections are required)\\n\", name);\n"
"    }\n"
"#elif defined(__APPLE__)\n"
"    {\n"
"        char *argv2[10];\n"
"        int n = 0;\n"
"        argv2[n++] = \"/usr/sbin/networksetup\";\n"
"        argv2[n++] = \"-createadhocnetwork\";\n"
"        argv2[n++] = \"en0\";\n"
"        argv2[n++] = (char *)name;\n"
"        argv2[n++] = \"6\";\n"
"        if (pw && pw[0]) { argv2[n++] = \"WPA2\"; argv2[n++] = (char *)pw; }\n"
"        argv2[n] = NULL;\n"
"        ok = ro_wireless_run(argv2) == 0;\n"
"        if (!ok) fprintf(stderr, \"start_wifi_hotspot: could not start hotspot '%s' (macOS Internet Sharing / ad-hoc networks are restricted; this works best on older macOS versions)\\n\", name);\n"
"    }\n"
"#elif defined(_WIN32)\n"
"    {\n"
"        if (strchr(name, '\"') || (pw && (strchr(pw, '\"') || strchr(pw, '%'))) || strchr(name, '%')) {\n"
"            fprintf(stderr, \"start_wifi_hotspot: name and password must not contain '\\\"' or '%%' on Windows\\n\");\n"
"        } else {\n"
"            char cmd[1024];\n"
"            if (pw && pw[0])\n"
"                snprintf(cmd, sizeof cmd, \"netsh wlan set hostednetwork mode=allow ssid=\\\"%s\\\" key=\\\"%s\\\" keyUsage=persistent\", name, pw);\n"
"            else\n"
"                snprintf(cmd, sizeof cmd, \"netsh wlan set hostednetwork mode=allow ssid=\\\"%s\\\"\", name);\n"
"            ok = system(cmd) == 0 && system(\"netsh wlan start hostednetwork\") == 0;\n"
"            if (!ok) fprintf(stderr, \"start_wifi_hotspot: could not start hosted network '%s'\\n\", name);\n"
"        }\n"
"    }\n"
"#else\n"
"    fprintf(stderr, \"start_wifi_hotspot: Wi-Fi hotspots are only supported on Linux, macOS and Windows for now\\n\");\n"
"    ok = 0;\n"
"#endif\n"
"    if (ok) {\n"
"        ro_wireless_kind = 1;\n"
"        snprintf(ro_wireless_ssid_buf, sizeof ro_wireless_ssid_buf, \"%s\", name);\n"
"    }\n"
"    return ok;\n"
"}\n"
"static int ro_stop_wifi_hotspot(void) {\n"
"#if defined(__linux__)\n"
"    {\n"
"        char *down[] = {\"nmcli\", \"connection\", \"down\", \"id\", \"rolang-hotspot\", NULL};\n"
"        (void)ro_wireless_run(down);\n"
"        return !ro_wifi_hotspot_active();\n"
"    }\n"
"#elif defined(__APPLE__)\n"
"    {\n"
"        char *off[] = {\"/usr/sbin/networksetup\", \"-setairportpower\", \"en0\", \"off\", NULL};\n"
"        char *on[] = {\"/usr/sbin/networksetup\", \"-setairportpower\", \"en0\", \"on\", NULL};\n"
"        int ok = ro_wireless_run(off) == 0;\n"
"        (void)ro_wireless_run(on);\n"
"        return ok;\n"
"    }\n"
"#elif defined(_WIN32)\n"
"    return system(\"netsh wlan stop hostednetwork\") == 0;\n"
"#else\n"
"    fprintf(stderr, \"stop_wifi_hotspot: not supported on this platform\\n\");\n"
"    return 0;\n"
"#endif\n"
"}\n"
"static int ro_set_bluetooth_discoverable(int on) {\n"
"#if defined(__linux__)\n"
"    {\n"
"        char *disc[] = {\"bluetoothctl\", \"discoverable\", on ? \"on\" : \"off\", NULL};\n"
"        int ok = ro_wireless_run(disc) == 0;\n"
"        if (!ok) fprintf(stderr, \"set_bluetooth_discoverable: could not %s discoverable mode (BlueZ is required)\\n\", on ? \"enable\" : \"disable\");\n"
"        return ok;\n"
"    }\n"
"#elif defined(__APPLE__)\n"
"    {\n"
"        char *disc[] = {\"blueutil\", \"--discoverable\", on ? \"on\" : \"off\", NULL};\n"
"        int ok = ro_wireless_run(disc) == 0;\n"
"        if (!ok) fprintf(stderr, \"set_bluetooth_discoverable: install blueutil (brew install blueutil) to toggle discoverable mode on macOS\\n\");\n"
"        return ok;\n"
"    }\n"
"#else\n"
"    fprintf(stderr, \"set_bluetooth_discoverable: not supported on this platform yet\\n\");\n"
"    (void)on;\n"
"    return 0;\n"
"#endif\n"
"}\n"
"static char *ro_bluetooth_name(void) {\n"
"    char *result = xstrdup2(\"\");\n"
"#if defined(__linux__)\n"
"    {\n"
"        char *out = ro_wireless_capture(\"bluetoothctl show 2>/dev/null\");\n"
"        const char *alias = strstr(out, \"Alias:\");\n"
"        const char *nm = strstr(out, \"Name:\");\n"
"        const char *src = alias ? alias + 6 : nm ? nm + 5 : NULL;\n"
"        if (src) {\n"
"            while (*src == ' ' || *src == '\\t') src++;\n"
"            const char *eol = strchr(src, '\\n');\n"
"            free(result);\n"
"            result = eol ? strndup(src, (size_t)(eol - src)) : xstrdup2(src);\n"
"        }\n"
"        free(out);\n"
"    }\n"
"#elif defined(__APPLE__)\n"
"    {\n"
"        char *out = ro_wireless_capture(\"blueutil --info 2>/dev/null\");\n"
"        const char *nm = strstr(out, \"name:\");\n"
"        if (nm) {\n"
"            const char *src = nm + 5;\n"
"            while (*src == ' ') src++;\n"
"            const char *eol = strchr(src, '\\n');\n"
"            free(result);\n"
"            result = eol ? strndup(src, (size_t)(eol - src)) : xstrdup2(src);\n"
"        }\n"
"        free(out);\n"
"    }\n"
"#endif\n"
"    return ro_str_box_take(result);\n"
"}\n"
"static int ro_wireless_create_password(int started, const char *pw) {\n"
"    if (!started) return 0;\n"
"    if (!pw) pw = \"\";\n"
"    if (ro_wireless_kind == 1) {\n"
"        if (!pw[0]) return 1;\n"
"        return ro_start_wifi_hotspot(ro_wireless_ssid_buf, pw);\n"
"    }\n"
"    if (ro_wireless_kind == 2) {\n"
"        if (!pw[0]) return 1;\n"
"        size_t len = strlen(pw);\n"
"        int digits = len >= 4 && len <= 6;\n"
"        for (size_t i = 0; digits && i < len; i++)\n"
"            if (pw[i] < '0' || pw[i] > '9') digits = 0;\n"
"        if (!digits) {\n"
"            fprintf(stderr, \"create_password: Bluetooth PIN must be 4-6 digits (or empty for no PIN)\\n\");\n"
"            return 0;\n"
"        }\n"
"#if defined(__linux__)\n"
"        {\n"
"            char *disc[] = {\"bluetoothctl\", \"discoverable\", \"on\", NULL};\n"
"            char *pair[] = {\"bluetoothctl\", \"pairable\", \"on\", NULL};\n"
"            return ro_wireless_run(disc) == 0 && ro_wireless_run(pair) == 0;\n"
"        }\n"
"#elif defined(__APPLE__)\n"
"        return ro_set_bluetooth_discoverable(1);\n"
"#else\n"
"        fprintf(stderr, \"create_password: not supported on this platform yet\\n\");\n"
"        return 0;\n"
"#endif\n"
"    }\n"
"    fprintf(stderr, \"create_password: no wifi/blues radio was started\\n\");\n"
"    return 0;\n"
"}\n"
;

static const char *EM_PRELUDE_HEAD =
"/* Generated by the RoLang compiler (rolang compile). Do not edit. */\n"
"#define _GNU_SOURCE\n"
"#if defined(__APPLE__)\n"
"#define _DARWIN_C_SOURCE\n"
"#else\n"
"#define _POSIX_C_SOURCE 200809L\n"
"#endif\n"
"#include <ctype.h>\n"
"#include <stdint.h>\n"
"#include <stdarg.h>\n"
"#include <stdio.h>\n"
"#include <stdlib.h>\n"
"#include <string.h>\n"
"#include <math.h>\n"
"#include <pthread.h>\n"
"#include <errno.h>\n"
"#include <sys/types.h>\n"
"#include <sys/stat.h>\n"
"#ifndef _WIN32\n"
"#include <sys/wait.h>\n"
"#endif\n"
"#include <unistd.h>\n"
"#if defined(__GNUC__) || defined(__clang__)\n"
"#define RO_INLINE static inline __attribute__((always_inline))\n"
"#else\n"
"#define RO_INLINE static inline\n"
"#endif\n"
"#ifndef MAP_ANONYMOUS\n"
"#if defined(__APPLE__)\n"
"#define MAP_ANONYMOUS MAP_ANON\n"
"#endif\n"
"#endif\n"
"#ifndef _SC_NPROCESSORS_ONLN\n"
"#if defined(__APPLE__)\n"
"#define _SC_NPROCESSORS_ONLN _SC_NPROCESSORS_CONF\n"
"#endif\n"
"#endif\n"
"\n"
"static void *xmalloc(size_t n) { void *p = malloc(n ? n : 1); if (!p) { fprintf(stderr, \"rolang: out of memory\\n\"); exit(1); } return p; }\n"
"static void *xrealloc(void *p, size_t n) { void *q = realloc(p, n ? n : 1); if (!q) { fprintf(stderr, \"rolang: out of memory\\n\"); exit(1); } return q; }\n"
"static char *xstrdup2(const char *s) { size_t n = strlen(s); char *p = xmalloc(n + 1); memcpy(p, s, n + 1); return p; }\n"
"/* Refcounted string boxes: every user-visible string value points\n"
" * at the data of a RoStrHdr (refcount immediately before it), so\n"
" * literals and computed strings share one retain/release discipline.\n"
" * Internal scratch buffers (format temps, StrBuf) stay raw. */\n"
"typedef struct RoStrHdr { int64_t refcount; int64_t len; int64_t cap; int64_t cplen; char data[]; } RoStrHdr;\n"
"static char *ro_str_box(const char *s) { size_t n = s ? strlen(s) : 0; RoStrHdr *b = xmalloc(sizeof(RoStrHdr) + n + 1); b->refcount = 1; b->len = (int64_t)n; b->cap = (int64_t)n; b->cplen = -1; if (s) memcpy(b->data, s, n); b->data[n] = 0; return b->data; }\n"
"static char *ro_str_box_take(char *s) { char *r = ro_str_box(s); free(s); return r; }\n"
"static char *ro_str_box_n(const char *s, size_t n) { RoStrHdr *b = xmalloc(sizeof(RoStrHdr) + n + 1); b->refcount = 1; b->len = (int64_t)n; b->cap = (int64_t)n; b->cplen = -1; if (n) memcpy(b->data, s, n); b->data[n] = 0; return b->data; }\n"
"/* Interned literal boxes (refcount -1 = immortal): retain/release\n"
" * are no-ops, so literals are safe in borrowed contexts. */\n"
"static char **ro_str_interned; static size_t ro_str_interned_n, ro_str_interned_cap;\n"
"static uint64_t ro_intern_hash(const char *s, size_t n) {\n"
"    uint64_t h = 1469598103934665603ULL ^ (uint64_t)n;\n"
"    for (size_t i = 0; i < n; i++) { h ^= (unsigned char)s[i]; h *= 1099511628211ULL; }\n"
"    return h;\n"
"}\n"
"static char *ro_str_box_intern_unlocked(const char *s) {\n"
"    if (!s) s = \"\";\n"
"    size_t n = strlen(s);\n"
"    uint64_t h = ro_intern_hash(s, n);\n"
"    if (!ro_str_interned_cap) {\n"
"        ro_str_interned_cap = 512;\n"
"        ro_str_interned = xmalloc(ro_str_interned_cap * sizeof(char *));\n"
"        memset(ro_str_interned, 0, ro_str_interned_cap * sizeof(char *));\n"
"    }\n"
"    if ((ro_str_interned_n + 1) * 10 > ro_str_interned_cap * 7) {\n"
"        size_t ncap = ro_str_interned_cap * 2;\n"
"        char **nt = xmalloc(ncap * sizeof(char *));\n"
"        memset(nt, 0, ncap * sizeof(char *));\n"
"        for (size_t j = 0; j < ro_str_interned_cap; j++) {\n"
"            char *b = ro_str_interned[j];\n"
"            if (!b) continue;\n"
"            RoStrHdr *bh = (RoStrHdr *)((char *)b - sizeof(RoStrHdr));\n"
"            size_t k = (size_t)ro_intern_hash(b, (size_t)bh->len) & (ncap - 1);\n"
"            while (nt[k]) k = (k + 1) & (ncap - 1);\n"
"            nt[k] = b;\n"
"        }\n"
"        free(ro_str_interned);\n"
"        ro_str_interned = nt; ro_str_interned_cap = ncap;\n"
"    }\n"
"    size_t mask = ro_str_interned_cap - 1;\n"
"    size_t i = (size_t)h & mask;\n"
"    while (ro_str_interned[i]) {\n"
"        char *b = ro_str_interned[i];\n"
"        RoStrHdr *bh = (RoStrHdr *)((char *)b - sizeof(RoStrHdr));\n"
"        if (bh->len == (int64_t)n && !memcmp(b, s, n)) return b;\n"
"        i = (i + 1) & mask;\n"
"    }\n"
"    char *r = ro_str_box(s);\n"
"    ((RoStrHdr *)((char *)r - sizeof(RoStrHdr)))->refcount = -1;\n"
"    ro_str_interned[i] = r; ro_str_interned_n++;\n"
"    return r;\n"
"}\n"
"static pthread_mutex_t ro_intern_lock = PTHREAD_MUTEX_INITIALIZER;\n"
"static char *ro_str_box_intern(const char *s) {\n"
"    /* Thread-local last-literal cache: the same C string literal at a\n"
"     * hot call site (colorgirl vars, literal args in loops) has a\n"
"     * stable address, so pointer identity compiles to a content hit\n"
"     * with no lock and no hash. Literals are static storage, so an\n"
"     * address can never be recycled for different contents. */\n"
"    static _Thread_local const char *ro_intern_last_lit;\n"
"    static _Thread_local char *ro_intern_last_box;\n"
"    if (s == ro_intern_last_lit) return ro_intern_last_box;\n"
"    pthread_mutex_lock(&ro_intern_lock);\n"
"    char *r = ro_str_box_intern_unlocked(s);\n"
"    pthread_mutex_unlock(&ro_intern_lock);\n"
"    ro_intern_last_lit = s; ro_intern_last_box = r;\n"
"    return r;\n"
"}\n"
"static void ro_str_retain(char *s) { if (!s) return; RoStrHdr *b = (RoStrHdr *)((char *)s - sizeof(RoStrHdr)); if (b->refcount >= 0) b->refcount++; }\n"
"static void ro_release_str(char *s) { if (!s) return; RoStrHdr *b = (RoStrHdr *)((char *)s - sizeof(RoStrHdr)); if (b->refcount > 0 && --b->refcount == 0) free(b); }\n"
"/* Linux execution (linux import): fork+execvp with inherited stdio. */\n"
"#include <spawn.h>\n"
"static int64_t ro_ex_spawn2(char *const argv[], char *const fallback[]) {\n"
"    fflush(stdout);\n"
"#ifdef _WIN32\n"
"    (void)argv; (void)fallback; return 127;\n"
"#else\n"
"    /* posix_spawn fast path (no fork where the libc supports it);\n"
"     * any failure falls through to the fork/execvp path below. */\n"
"    if (argv[0] && !fallback) {\n"
"        extern char **environ;\n"
"        pid_t spid = 0;\n"
"        if (posix_spawn(&spid, argv[0], NULL, NULL, argv, environ) == 0) {\n"
"            int st = 0;\n"
"            while (waitpid(spid, &st, 0) < 0) if (errno != EINTR) return 127;\n"
"            if (WIFEXITED(st)) return WEXITSTATUS(st);\n"
"            if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);\n"
"            return 127;\n"
"        }\n"
"    }\n"
"    pid_t pid = fork();\n"
"    if (pid == 0) {\n"
"        execvp(argv[0], argv);\n"
"        int e = errno;\n"
"        if (fallback && e == ENOENT) execvp(fallback[0], fallback);\n"
"        fprintf(stderr, \"ex_cmd: cannot execute '%s': %s\\n\", argv[0], strerror(e));\n"
"        _exit(127);\n"
"    }\n"
"    if (pid < 0) return 127;\n"
"    int st = 0;\n"
"    while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) return 127;\n"
"    if (WIFEXITED(st)) return WEXITSTATUS(st);\n"
"    if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);\n"
"    return 127;\n"
"#endif\n"
"}\n"
"static int64_t ro_ex_run_argv(char **argv, int64_t n) {\n"
"    if (n <= 0) return 0;\n"
"    char **av = xmalloc(sizeof(char *) * (size_t)(n + 1));\n"
"    for (int64_t i = 0; i < n; i++) av[i] = argv[i];\n"
"    av[n] = NULL;\n"
"    int64_t rc = ro_ex_spawn2(av, NULL);\n"
"    free(av);\n"
"    return rc;\n"
"}\n"
"static int64_t ro_ex_run_lang(const char *path, const char *file, int line) {\n"
"    const char *dot = strrchr(path, '.');\n"
"    const char *slash = strrchr(path, '/');\n"
"    const char *ext = (dot && (!slash || dot > slash) && dot[1]) ? dot + 1 : \"\";\n"
"    if (!strcmp(ext, \"py\")) { char *a1[] = {\"python3\", (char *)path, NULL}; char *a2[] = {\"python\", (char *)path, NULL}; return ro_ex_spawn2(a1, a2); }\n"
"    if (!strcmp(ext, \"go\")) { char *a[] = {\"go\", \"run\", (char *)path, NULL}; return ro_ex_spawn2(a, NULL); }\n"
"    const char *compiler = NULL;\n"
"    if (!strcmp(ext, \"c\")) compiler = \"cc\";\n"
"    else if (!strcmp(ext, \"cpp\") || !strcmp(ext, \"cc\") || !strcmp(ext, \"cxx\")) compiler = \"c++\";\n"
"    else if (!strcmp(ext, \"rs\")) compiler = \"rustc\";\n"
"    if (compiler) {\n"
"        const char *td = getenv(\"TMPDIR\"); if (!td || !*td) td = \"/tmp\";\n"
"        char tmpl[1024]; snprintf(tmpl, sizeof tmpl, \"%s/rolang-ex-XXXXXX\", td);\n"
"        int fd = mkstemp(tmpl); if (fd < 0) return 127; close(fd);\n"
"        char *ca[] = {(char *)compiler, !strcmp(ext, \"rs\") ? (char *)\"-O\" : (char *)\"-O2\", (char *)\"-o\", tmpl, (char *)path, NULL};\n"
"        int64_t crc = ro_ex_spawn2(ca, NULL);\n"
"        if (crc != 0) { unlink(tmpl); return crc; }\n"
"        char *ra[] = {tmpl, NULL};\n"
"        int64_t rc = ro_ex_spawn2(ra, NULL);\n"
"        unlink(tmpl);\n"
"        return rc;\n"
"    }\n"
"    static const struct { const char *ext; const char *interp; } direct[] = {\n"
"        {\"js\", \"node\"}, {\"mjs\", \"node\"}, {\"sh\", \"bash\"}, {\"bash\", \"bash\"},\n"
"        {\"rb\", \"ruby\"}, {\"pl\", \"perl\"}, {\"php\", \"php\"}, {\"lua\", \"lua\"}, {\"java\", \"java\"},\n"
"    };\n"
"    for (size_t i = 0; i < sizeof(direct) / sizeof(direct[0]); i++)\n"
"        if (!strcmp(ext, direct[i].ext)) { char *a[] = {(char *)direct[i].interp, (char *)path, NULL}; return ro_ex_spawn2(a, NULL); }\n"
"    fprintf(stderr, \"%s:%d: error: ex_lang: cannot determine interpreter for '%s'\\n\", file, line, path);\n"
"    exit(1);\n"
"}\n"
"static int64_t ro_ex_dispatch(char **argv, int64_t n, const char *flags, int64_t mode, const char *file, int line) {\n"
"    int64_t first = 0, last = 0;\n"
"    char **seg = xmalloc(sizeof(char *) * (size_t)(n + 1));\n"
"    int64_t sn = 0;\n"
"    for (int64_t i = 0; i < n; i++) {\n"
"        size_t tlen = strlen(argv[i]);\n"
"        int braced = tlen >= 2 && argv[i][0] == '{' && argv[i][tlen - 1] == '}';\n"
"        int isl = (flags && flags[i] == 'L') || braced;\n"
"        if (mode == 1 || isl) {\n"
"            if (sn > 0) { int64_t rc = ro_ex_run_argv(seg, sn); if (rc != 0 && !first) first = rc; last = rc; sn = 0; }\n"
"            char *path = argv[i]; char *stripped = NULL;\n"
"            if (braced) { stripped = xmalloc(tlen - 1); memcpy(stripped, argv[i] + 1, tlen - 2); stripped[tlen - 2] = 0; path = stripped; }\n"
"            int64_t rc = ro_ex_run_lang(path, file, line);\n"
"            free(stripped);\n"
"            if (rc != 0 && !first) first = rc;\n"
"            last = rc;\n"
"        } else seg[sn++] = argv[i];\n"
"    }\n"
"    if (sn > 0) { int64_t rc = ro_ex_run_argv(seg, sn); if (rc != 0 && !first) first = rc; last = rc; }\n"
"    free(seg);\n"
"    return first ? first : last;\n"
"}\n"
"\n"
"/* CLI parsing (CLI import; mirrors the interpreter in rolang.c). */\n"
"static int ro_argc;\n"
"static char **ro_argv;\n"
"static void ro_cli_print_app_usage(FILE *out, const char *app, const char **cmds, const char **abouts, int64_t ncmds) {\n"
"    fprintf(out, \"Usage: %s <command>\\n\", app);\n"
"    int any = 0;\n"
"    for (int64_t i = 0; i < ncmds; i++) if (abouts[i] && abouts[i][0]) any = 1;\n"
"    if (any) {\n"
"        fprintf(out, \"\\nCommands:\\n\");\n"
"        for (int64_t i = 0; i < ncmds; i++) {\n"
"            if (abouts[i] && abouts[i][0]) fprintf(out, \"  %s  %s\\n\", cmds[i], abouts[i]);\n"
"            else fprintf(out, \"  %s\\n\", cmds[i]);\n"
"        }\n"
"    }\n"
"}\n"
"static void ro_cli_print_cmd_usage(FILE *out, const char *app, const char *cmdname, const char **pnames, const char **pabouts, const char **pdefaults, const int64_t *pkinds, int64_t off, int64_t cnt) {\n"
"    fprintf(out, \"Usage: %s %s\", app, cmdname);\n"
"    for (int64_t i = 0; i < cnt; i++) {\n"
"        if (pkinds[off + i] == 0) fprintf(out, \" [--%s]\", pnames[off + i]);\n"
"        else if (pkinds[off + i] == 1) fprintf(out, \" [--%s VALUE]\", pnames[off + i]);\n"
"        else if (pdefaults[off + i]) fprintf(out, \" [%s]\", pnames[off + i]);\n"
"        else fprintf(out, \" <%s>\", pnames[off + i]);\n"
"    }\n"
"    fprintf(out, \"\\n\");\n"
"    for (int64_t i = 0; i < cnt; i++) {\n"
"        fprintf(out, \"  \");\n"
"        if (pkinds[off + i] == 2) fprintf(out, \"<%s>\", pnames[off + i]);\n"
"        else fprintf(out, \"--%s%s\", pnames[off + i], pkinds[off + i] == 1 ? \" VALUE\" : \"\");\n"
"        if (pabouts[off + i] && pabouts[off + i][0]) fprintf(out, \"  %s\", pabouts[off + i]);\n"
"        if (pdefaults[off + i] && pkinds[off + i] != 0) fprintf(out, \" [default: %s]\", pdefaults[off + i]);\n"
"        fprintf(out, \"\\n\");\n"
"    }\n"
"}\n"
"static int64_t ro_cli_parse(int argc, char **argv, const char *app, const char **cmds, const char **abouts, int64_t ncmds, const char **pnames, const char **pabouts, const char **pdefaults, const int64_t *pkinds, const int64_t *poffs, const int64_t *pcnts, char ***vals_out, int64_t **flags_out) {\n"
"    *vals_out = NULL; *flags_out = NULL;\n"
"    if (argc < 2 || !strcmp(argv[1], \"-h\") || !strcmp(argv[1], \"--help\")) { ro_cli_print_app_usage(stdout, app, cmds, abouts, ncmds); exit(0); }\n"
"    int64_t idx = -1;\n"
"    for (int64_t i = 0; i < ncmds; i++) if (!strcmp(argv[1], cmds[i])) idx = i;\n"
"    if (idx < 0) { fprintf(stderr, \"unknown command '%s'\\n\", argv[1]); ro_cli_print_app_usage(stderr, app, cmds, abouts, ncmds); exit(2); }\n"
"    int64_t off = poffs[idx], cnt = pcnts[idx];\n"
"    for (int i = 2; i < argc; i++) if (!strcmp(argv[i], \"-h\") || !strcmp(argv[i], \"--help\")) { ro_cli_print_cmd_usage(stdout, app, cmds[idx], pnames, pabouts, pdefaults, pkinds, off, cnt); exit(0); }\n"
"    char **vals = xmalloc(sizeof(char *) * (size_t)(cnt > 0 ? cnt : 1));\n"
"    int64_t *flags = xmalloc(sizeof(int64_t) * (size_t)(cnt > 0 ? cnt : 1));\n"
"    for (int64_t i = 0; i < cnt; i++) { flags[i] = 0; vals[i] = pkinds[off + i] == 1 ? ro_str_box(pdefaults[off + i] ? pdefaults[off + i] : \"\") : NULL; }\n"
"    int64_t next_arg = 0;\n"
"    for (int i = 2; i < argc; i++) {\n"
"        char *a = argv[i];\n"
"        if (a[0] == '-' && a[1] == '-' && a[2]) {\n"
"            char *eq = strchr(a, '=');\n"
"            char *nm = a + 2;\n"
"            int64_t nl = eq ? (int64_t)(eq - (a + 2)) : (int64_t)strlen(a + 2);\n"
"            int64_t found = -1;\n"
"            for (int64_t pi = 0; pi < cnt; pi++) if (pkinds[off + pi] != 2 && (int64_t)strlen(pnames[off + pi]) == nl && !strncmp(pnames[off + pi], nm, (size_t)nl)) found = pi;\n"
"            if (found < 0) { fprintf(stderr, \"error: unknown option '--%.*s'\\n\", (int)nl, nm); ro_cli_print_cmd_usage(stderr, app, cmds[idx], pnames, pabouts, pdefaults, pkinds, off, cnt); exit(2); }\n"
"            if (pkinds[off + found] == 0) {\n"
"                if (eq) { fprintf(stderr, \"error: option '--%.*s' does not take a value\\n\", (int)nl, nm); ro_cli_print_cmd_usage(stderr, app, cmds[idx], pnames, pabouts, pdefaults, pkinds, off, cnt); exit(2); }\n"
"                flags[found] = 1;\n"
"            } else {\n"
"                const char *val = NULL;\n"
"                if (eq) val = eq + 1;\n"
"                else if (i + 1 < argc) val = argv[++i];\n"
"                else { fprintf(stderr, \"error: option '--%.*s' needs a value\\n\", (int)nl, nm); ro_cli_print_cmd_usage(stderr, app, cmds[idx], pnames, pabouts, pdefaults, pkinds, off, cnt); exit(2); }\n"
"                ro_release_str(vals[found]);\n"
"                vals[found] = ro_str_box(val);\n"
"            }\n"
"        } else if (a[0] == '-' && a[1] && strcmp(a, \"-\")) {\n"
"            fprintf(stderr, \"error: unknown option '%s'\\n\", a);\n"
"            ro_cli_print_cmd_usage(stderr, app, cmds[idx], pnames, pabouts, pdefaults, pkinds, off, cnt);\n"
"            exit(2);\n"
"        } else {\n"
"            int64_t pick = -1; int64_t seen = 0;\n"
"            for (int64_t pi = 0; pi < cnt; pi++) { if (pkinds[off + pi] != 2) continue; if (seen == next_arg) { pick = pi; break; } seen++; }\n"
"            if (pick < 0) { fprintf(stderr, \"error: unexpected argument '%s'\\n\", a); ro_cli_print_cmd_usage(stderr, app, cmds[idx], pnames, pabouts, pdefaults, pkinds, off, cnt); exit(2); }\n"
"            vals[pick] = ro_str_box(a);\n"
"            next_arg++;\n"
"        }\n"
"    }\n"
"    for (int64_t i = 0; i < cnt; i++) {\n"
"        if (pkinds[off + i] != 2 || vals[i]) continue;\n"
"        if (pdefaults[off + i]) vals[i] = ro_str_box(pdefaults[off + i]);\n"
"        else { fprintf(stderr, \"error: missing argument '%s'\\n\", pnames[off + i]); ro_cli_print_cmd_usage(stderr, app, cmds[idx], pnames, pabouts, pdefaults, pkinds, off, cnt); exit(2); }\n"
"    }\n"
"    *vals_out = vals;\n"
"    *flags_out = flags;\n"
"    return idx;\n"
"}\n"
"\n"
"typedef struct { char *buf; size_t len, cap; } StrBuf;\n"
"static void sb_putc(StrBuf *sb, char c) {\n"
"    if (sb->len + 2 > sb->cap) { sb->cap = sb->cap ? sb->cap * 2 : 64; sb->buf = xrealloc(sb->buf, sb->cap); }\n"
"    sb->buf[sb->len++] = c; sb->buf[sb->len] = 0;\n"
"}\n"
"static void sb_putn(StrBuf *sb, const char *s, size_t n) {\n"
"    if (sb->len + n + 1 > sb->cap) {\n"
"        size_t ncap = sb->cap ? sb->cap : 64;\n"
"        while (sb->len + n + 1 > ncap) ncap *= 2;\n"
"        sb->buf = xrealloc(sb->buf, ncap);\n"
"        sb->cap = ncap;\n"
"    }\n"
"    memcpy(sb->buf + sb->len, s, n);\n"
"    sb->len += n;\n"
"    sb->buf[sb->len] = 0;\n"
"}\n"
"static void sb_puts(StrBuf *sb, const char *s) { if (!s) return; sb_putn(sb, s, strlen(s)); }\n"
"\n";

static const char EM_GUI_PRELUDE[] =
"/* GUI windows (GUI import). X11 is loaded with dlopen at runtime, so\n"
" * programs that do not use the GUI import never depend on libX11.\n"
" * Layout, headless transcript and error text mirror the interpreter\n"
" * implementation in rolang.c. Link with -ldl (added by the compiler\n"
" * driver when the GUI import is present). */\n"
"#include <dlfcn.h>\n"
"typedef struct RoGuiX11 {\n"
"    void *handle;\n"
"    void *(*pOpenDisplay)(const char *);\n"
"    int (*pCloseDisplay)(void *);\n"
"    unsigned long (*pDefaultRootWindow)(void *);\n"
"    int (*pDefaultScreen)(void *);\n"
"    unsigned long (*pBlackPixel)(void *, int);\n"
"    unsigned long (*pWhitePixel)(void *, int);\n"
"    unsigned long (*pCreateSimpleWindow)(void *, unsigned long, int, int,\n"
"        unsigned int, unsigned int, unsigned int, unsigned long, unsigned long);\n"
"    int (*pStoreName)(void *, unsigned long, const char *);\n"
"    int (*pMapWindow)(void *, unsigned long);\n"
"    int (*pSelectInput)(void *, unsigned long, long);\n"
"    void (*pNextEvent)(void *, void *);\n"
"    void *(*pCreateGC)(void *, unsigned long, unsigned long, void *);\n"
"    int (*pFreeGC)(void *, void *);\n"
"    int (*pSetForeground)(void *, void *, unsigned long);\n"
"    int (*pDrawString)(void *, unsigned long, void *, int, int, const char *, int);\n"
"    int (*pDrawRectangle)(void *, unsigned long, void *, int, int, unsigned int, unsigned int);\n"
"    int (*pDrawLine)(void *, unsigned long, void *, int, int, int, int);\n"
"    int (*pClearWindow)(void *, unsigned long);\n"
"    unsigned long (*pInternAtom)(void *, const char *, int);\n"
"    int (*pSetWMProtocols)(void *, unsigned long, unsigned long *, int);\n"
"    int (*pLookupString)(void *, char *, int, unsigned long *, void *);\n"
"    int (*pDestroyWindow)(void *, unsigned long);\n"
"    int (*pFlush)(void *);\n"
"} RoGuiX11;\n"
"typedef struct RoGuiBtnEvent {\n"
"    int type; unsigned long serial; int send_event; void *display;\n"
"    unsigned long window, root, subwindow, time;\n"
"    int x, y, x_root, y_root;\n"
"    unsigned int state, button; int same_screen;\n"
"} RoGuiBtnEvent;\n"
"typedef struct RoGuiKeyEvent {\n"
"    int type; unsigned long serial; int send_event; void *display;\n"
"    unsigned long window, root, subwindow, time;\n"
"    int x, y, x_root, y_root;\n"
"    unsigned int state, keycode; int same_screen;\n"
"} RoGuiKeyEvent;\n"
"typedef struct RoGuiClientEvent {\n"
"    int type; unsigned long serial; int send_event; void *display;\n"
"    unsigned long window, message_type; int format;\n"
"    union { char b[20]; long l[5]; short s[10]; } data;\n"
"} RoGuiClientEvent;\n"
"typedef union RoGuiEvent {\n"
"    int type;\n"
"    RoGuiBtnEvent button;\n"
"    RoGuiKeyEvent key;\n"
"    RoGuiClientEvent client;\n"
"    char pad[192];\n"
"} RoGuiEvent;\n"
"typedef struct RoGuiWidget {\n"
"    int kind;                 /* 'l' label, 'b' button, 'e' entry, 'c' checkbox */\n"
"    const char *text;\n"
"    char **sptr;              /* label/entry string slot, or NULL */\n"
"    _Bool *bptr;              /* checkbox slot, or NULL */\n"
"    char buf[256];            /* entry edit buffer */\n"
"    int x, y, w, h;\n"
"} RoGuiWidget;\n"
"typedef struct RoGuiWin {\n"
"    RoGuiX11 *x;\n"
"    void *dpy;\n"
"    void *gc;\n"
"    unsigned long win;\n"
"    unsigned long black, white;\n"
"    unsigned long delete_atom;\n"
"    int focus;\n"
"    int close_requested;\n"
"} RoGuiWin;\n"
"static RoGuiX11 *ro_gui_load(void) {\n"
"    static RoGuiX11 *cached;\n"
"    static int tried;\n"
"    if (tried) return cached;\n"
"    tried = 1;\n"
"    RoGuiX11 *x = xmalloc(sizeof *x);\n"
"    memset(x, 0, sizeof *x);\n"
"    x->handle = dlopen(\"libX11.so.6\", RTLD_NOW);\n"
"    if (!x->handle) x->handle = dlopen(\"libX11.so\", RTLD_NOW);\n"
"    if (!x->handle) { free(x); return NULL; }\n"
"#define RO_GUI_SYM(field, sym) do { \\\n"
"    *(void **)&x->field = dlsym(x->handle, sym); \\\n"
"    if (!x->field) { dlclose(x->handle); free(x); return NULL; } \\\n"
"} while (0)\n"
"    RO_GUI_SYM(pOpenDisplay, \"XOpenDisplay\");\n"
"    RO_GUI_SYM(pCloseDisplay, \"XCloseDisplay\");\n"
"    RO_GUI_SYM(pDefaultRootWindow, \"XDefaultRootWindow\");\n"
"    RO_GUI_SYM(pDefaultScreen, \"XDefaultScreen\");\n"
"    RO_GUI_SYM(pBlackPixel, \"XBlackPixel\");\n"
"    RO_GUI_SYM(pWhitePixel, \"XWhitePixel\");\n"
"    RO_GUI_SYM(pCreateSimpleWindow, \"XCreateSimpleWindow\");\n"
"    RO_GUI_SYM(pStoreName, \"XStoreName\");\n"
"    RO_GUI_SYM(pMapWindow, \"XMapWindow\");\n"
"    RO_GUI_SYM(pSelectInput, \"XSelectInput\");\n"
"    RO_GUI_SYM(pNextEvent, \"XNextEvent\");\n"
"    RO_GUI_SYM(pCreateGC, \"XCreateGC\");\n"
"    RO_GUI_SYM(pFreeGC, \"XFreeGC\");\n"
"    RO_GUI_SYM(pSetForeground, \"XSetForeground\");\n"
"    RO_GUI_SYM(pDrawString, \"XDrawString\");\n"
"    RO_GUI_SYM(pDrawRectangle, \"XDrawRectangle\");\n"
"    RO_GUI_SYM(pDrawLine, \"XDrawLine\");\n"
"    RO_GUI_SYM(pClearWindow, \"XClearWindow\");\n"
"    RO_GUI_SYM(pInternAtom, \"XInternAtom\");\n"
"    RO_GUI_SYM(pSetWMProtocols, \"XSetWMProtocols\");\n"
"    RO_GUI_SYM(pLookupString, \"XLookupString\");\n"
"    RO_GUI_SYM(pDestroyWindow, \"XDestroyWindow\");\n"
"    RO_GUI_SYM(pFlush, \"XFlush\");\n"
"#undef RO_GUI_SYM\n"
"    cached = x;\n"
"    return x;\n"
"}\n"
"static void ro_gui_layout(RoGuiWidget *ws, int64_t n) {\n"
"    for (int64_t i = 0; i < n; i++) {\n"
"        int y = 12 + (int)i * 36;\n"
"        ws[i].y = y;\n"
"        ws[i].h = 28;\n"
"        if (ws[i].kind == 'b') { ws[i].x = 16; ws[i].w = 220; }\n"
"        else if (ws[i].kind == 'e') { ws[i].x = 170; ws[i].w = 300; }\n"
"        else if (ws[i].kind == 'c') { ws[i].x = 16; ws[i].w = 20; ws[i].h = 20; ws[i].y = y + 4; }\n"
"        else { ws[i].x = 16; ws[i].w = 488; }\n"
"    }\n"
"}\n"
"static RoGuiWin *ro_gui_open(const char *title, RoGuiWidget *ws, int64_t n) {\n"
"    RoGuiX11 *x = ro_gui_load();\n"
"    if (!x) return NULL;\n"
"    RoGuiWin *g = xmalloc(sizeof *g);\n"
"    memset(g, 0, sizeof *g);\n"
"    g->x = x;\n"
"    g->focus = -1;\n"
"    g->dpy = x->pOpenDisplay(NULL);\n"
"    if (!g->dpy) { free(g); return NULL; }\n"
"    ro_gui_layout(ws, n);\n"
"    int scr = x->pDefaultScreen(g->dpy);\n"
"    g->black = x->pBlackPixel(g->dpy, scr);\n"
"    g->white = x->pWhitePixel(g->dpy, scr);\n"
"    unsigned long root = x->pDefaultRootWindow(g->dpy);\n"
"    unsigned int height = (unsigned int)(24 + n * 36);\n"
"    if (height < 120) height = 120;\n"
"    g->win = x->pCreateSimpleWindow(g->dpy, root, 40, 40, 520, height, 1,\n"
"                                    g->black, g->white);\n"
"    if (!g->win) { x->pCloseDisplay(g->dpy); free(g); return NULL; }\n"
"    x->pStoreName(g->dpy, g->win, title ? title : \"\");\n"
"    g->gc = x->pCreateGC(g->dpy, g->win, 0, NULL);\n"
"    long mask = (1L << 0) | (1L << 2) | (1L << 15) | (1L << 17);\n"
"    x->pSelectInput(g->dpy, g->win, mask);\n"
"    g->delete_atom = x->pInternAtom(g->dpy, \"WM_DELETE_WINDOW\", 0);\n"
"    if (g->delete_atom)\n"
"        x->pSetWMProtocols(g->dpy, g->win, &g->delete_atom, 1);\n"
"    x->pMapWindow(g->dpy, g->win);\n"
"    x->pFlush(g->dpy);\n"
"    return g;\n"
"}\n"
"static void ro_gui_draw(RoGuiWin *g, RoGuiWidget *ws, int64_t n) {\n"
"    RoGuiX11 *x = g->x;\n"
"    x->pClearWindow(g->dpy, g->win);\n"
"    x->pSetForeground(g->dpy, g->gc, g->black);\n"
"    for (int64_t i = 0; i < n; i++) {\n"
"        RoGuiWidget *w = &ws[i];\n"
"        const char *txt = w->text ? w->text : \"\";\n"
"        if (w->kind == 'l') {\n"
"            const char *s = (w->sptr && *w->sptr) ? *w->sptr : txt;\n"
"            x->pDrawString(g->dpy, g->win, g->gc, 16, w->y + 20, s, (int)strlen(s));\n"
"        } else if (w->kind == 'b') {\n"
"            x->pDrawRectangle(g->dpy, g->win, g->gc, w->x, w->y,\n"
"                              (unsigned int)w->w, (unsigned int)w->h);\n"
"            x->pDrawString(g->dpy, g->win, g->gc, w->x + 10, w->y + 20, txt, (int)strlen(txt));\n"
"        } else if (w->kind == 'e') {\n"
"            if (w->sptr && *w->sptr) {\n"
"                strncpy(w->buf, *w->sptr, 255);\n"
"                w->buf[255] = 0;\n"
"            }\n"
"            x->pDrawString(g->dpy, g->win, g->gc, 16, w->y + 20, txt, (int)strlen(txt));\n"
"            x->pDrawRectangle(g->dpy, g->win, g->gc, w->x, w->y,\n"
"                              (unsigned int)w->w, (unsigned int)w->h);\n"
"            x->pDrawString(g->dpy, g->win, g->gc, w->x + 8, w->y + 20,\n"
"                           w->buf, (int)strlen(w->buf));\n"
"            if (g->focus == (int)i)\n"
"                x->pDrawLine(g->dpy, g->win, g->gc, w->x + 8, w->y + 24,\n"
"                             w->x + 8 + (int)(strlen(w->buf) * 8) + 6, w->y + 24);\n"
"        } else if (w->kind == 'c') {\n"
"            x->pDrawRectangle(g->dpy, g->win, g->gc, w->x, w->y, 20, 20);\n"
"            if (w->bptr && *w->bptr) {\n"
"                x->pDrawLine(g->dpy, g->win, g->gc, w->x + 3, w->y + 3, w->x + 17, w->y + 17);\n"
"                x->pDrawLine(g->dpy, g->win, g->gc, w->x + 17, w->y + 3, w->x + 3, w->y + 17);\n"
"            }\n"
"            x->pDrawString(g->dpy, g->win, g->gc, w->x + 28, w->y + 16, txt, (int)strlen(txt));\n"
"        }\n"
"    }\n"
"    x->pFlush(g->dpy);\n"
"}\n"
"/* Returns 1 = button clicked (*btn = widget index), 2 = window closed\n"
" * by the window manager, 0 = something else (redraw). */\n"
"static int64_t ro_gui_next(RoGuiWin *g, RoGuiWidget *ws, int64_t n, int64_t *btn) {\n"
"    RoGuiX11 *x = g->x;\n"
"    RoGuiEvent ev;\n"
"    x->pNextEvent(g->dpy, &ev);\n"
"    if (ev.type == 33) {              /* ClientMessage */\n"
"        if (ev.client.data.l[0] == (long)g->delete_atom) return 2;\n"
"        return 0;\n"
"    }\n"
"    if (ev.type == 4) {               /* ButtonPress */\n"
"        int mx = ev.button.x, my = ev.button.y;\n"
"        for (int64_t i = 0; i < n; i++) {\n"
"            RoGuiWidget *w = &ws[i];\n"
"            if (mx < w->x || mx >= w->x + w->w || my < w->y || my >= w->y + w->h) continue;\n"
"            if (w->kind == 'b') { *btn = i; return 1; }\n"
"            if (w->kind == 'e') { g->focus = (int)i; return 0; }\n"
"            if (w->kind == 'c' && w->bptr) { *w->bptr = !*w->bptr; return 0; }\n"
"        }\n"
"        return 0;\n"
"    }\n"
"    if (ev.type == 2) {               /* KeyPress */\n"
"        if (g->focus < 0 || g->focus >= n) return 0;\n"
"        RoGuiWidget *w = &ws[g->focus];\n"
"        if (w->kind != 'e') return 0;\n"
"        char tmp[16];\n"
"        unsigned long sym = 0;\n"
"        int cnt = x->pLookupString(&ev.key, tmp, (int)sizeof(tmp) - 1, &sym, NULL);\n"
"        if (cnt > (int)sizeof(tmp) - 1) cnt = (int)sizeof(tmp) - 1;\n"
"        tmp[cnt > 0 ? cnt : 0] = 0;\n"
"        size_t len = strlen(w->buf);\n"
"        if (sym == 0xff08UL) {            /* Backspace */\n"
"            if (len > 0) w->buf[len - 1] = 0;\n"
"        } else if (cnt > 0 && (unsigned char)tmp[0] >= 32 && (unsigned char)tmp[0] < 127) {\n"
"            if (len < 255) { w->buf[len] = tmp[0]; w->buf[len + 1] = 0; }\n"
"        } else {\n"
"            return 0;\n"
"        }\n"
"        if (w->sptr) {\n"
"            ro_release_str(*w->sptr);\n"
"            *w->sptr = ro_str_box(w->buf);\n"
"        }\n"
"        return 0;\n"
"    }\n"
"    return 0;\n"
"}\n"
"static void ro_gui_request_close(RoGuiWin *g) { if (g) g->close_requested = 1; }\n"
"static int ro_gui_closed(RoGuiWin *g) { return g ? g->close_requested : 1; }\n"
"static void ro_gui_close(RoGuiWin *g) {\n"
"    if (!g) return;\n"
"    RoGuiX11 *x = g->x;\n"
"    if (g->gc) x->pFreeGC(g->dpy, g->gc);\n"
"    if (g->win) x->pDestroyWindow(g->dpy, g->win);\n"
"    if (g->dpy) x->pCloseDisplay(g->dpy);\n"
"    free(g);\n"
"}\n"
;

static const char EM_SOCK_PRELUDE[] =
"/* Sockets (socket import). Messages and exit codes mirror the\n"
" * interpreter implementation in rolang.c exactly. */\n"
"#include <arpa/inet.h>\n"
"#include <netdb.h>\n"
"#include <netinet/in.h>\n"
"#include <sys/socket.h>\n"
"#include <sys/time.h>\n"
"#ifndef _WIN32\n"
"#include <poll.h>\n"
"#include <fcntl.h>\n"
"#endif\n"
"typedef struct RoSock {\n"
"    int listen_fd, conn_fd, fd;\n"
"    int is_server, udp, connected, has_peer;\n"
"    char *addr_str;\n"
"    struct sockaddr_storage peer;\n"
"    socklen_t peerlen;\n"
"    struct sockaddr_storage addr;\n"
"    socklen_t addrlen;\n"
"    int64_t timeout_secs;\n"
"    int64_t timeout_ms;\n"
"    int timeout_set;\n"
"} RoSock;\n"
"static _Noreturn void ro_sock_die(const char *kind, const char *msg) {\n"
"    int code = strcmp(kind, \"network\") == 0 ? 8 :\n"
"               strcmp(kind, \"timeout\") == 0 ? 14 : 10;\n"
"    fprintf(stderr, \"error[%s]: %s\\n\", kind, msg);\n"
"    exit(code);\n"
"}\n"
"static void ro_sock_die_errno(const char *kind, const char *prefix) {\n"
"    char buf[512];\n"
"    snprintf(buf, sizeof buf, \"%s: %s\", prefix, strerror(errno));\n"
"    ro_sock_die(kind, buf);\n"
"}\n"
"static _Thread_local char ro_sin_cache_host[256];\n"
"static _Thread_local struct sockaddr_storage ro_sin_cache_addr;\n"
"static _Thread_local socklen_t ro_sin_cache_len;\n"
"static _Thread_local int ro_sin_cache_valid;\n"
"static void ro_sock_parse_addr(RoSock *rt, const char *addr) {\n"
"    const char *colon = strrchr(addr, ':');\n"
"    if (!colon || colon == addr + strlen(addr) - 1) {\n"
"        char buf[512];\n"
"        snprintf(buf, sizeof buf, \"address \\\"%s\\\" needs host:port (like \\\"127.0.0.1:9000\\\")\", addr);\n"
"        ro_sock_die(\"state\", buf);\n"
"    }\n"
"    rt->addr_str = xstrdup2(addr);\n"
"    size_t hostlen = (size_t)(colon - addr);\n"
"    char *host = xmalloc(hostlen + 1);\n"
"    memcpy(host, addr, hostlen);\n"
"    host[hostlen] = 0;\n"
"    const char *port = colon + 1;\n"
"    {\n"
"        struct sockaddr_in sin;\n"
"        memset(&sin, 0, sizeof sin);\n"
"        if (inet_pton(AF_INET, host, &sin.sin_addr) == 1) {\n"
"            long pv = 0; int pok = *port != 0;\n"
"            for (const char *pp = port; *pp; pp++) {\n"
"                if (*pp < '0' || *pp > '9') { pok = 0; break; }\n"
"                pv = pv * 10 + (*pp - '0');\n"
"                if (pv > 65535) { pok = 0; break; }\n"
"            }\n"
"            if (pok) {\n"
"                sin.sin_family = AF_INET;\n"
"                sin.sin_port = htons((unsigned short)pv);\n"
"                memcpy(&rt->addr, &sin, sizeof sin);\n"
"                rt->addrlen = (socklen_t)sizeof sin;\n"
"                rt->peerlen = rt->addrlen;\n"
"                memcpy(&rt->peer, &rt->addr, rt->addrlen);\n"
"                if (!rt->is_server) rt->has_peer = 1;\n"
"                free(host);\n"
"                return;\n"
"            }\n"
"        }\n"
"    }\n"
"    {\n"
"        long pv = 0; int pok = *port != 0;\n"
"        for (const char *pp = port; *pp; pp++) {\n"
"            if (*pp < '0' || *pp > '9') { pok = 0; break; }\n"
"            pv = pv * 10 + (*pp - '0');\n"
"            if (pv > 65535) { pok = 0; break; }\n"
"        }\n"
"        if (pok && ro_sin_cache_valid && strcmp(ro_sin_cache_host, host) == 0) {\n"
"            memcpy(&rt->addr, &ro_sin_cache_addr, ro_sin_cache_len);\n"
"            rt->addrlen = ro_sin_cache_len;\n"
"            if (ro_sin_cache_addr.ss_family == AF_INET)\n"
"                ((struct sockaddr_in *)&rt->addr)->sin_port = htons((unsigned short)pv);\n"
"            else if (ro_sin_cache_addr.ss_family == AF_INET6)\n"
"                ((struct sockaddr_in6 *)&rt->addr)->sin6_port = htons((unsigned short)pv);\n"
"            rt->peerlen = rt->addrlen;\n"
"            memcpy(&rt->peer, &rt->addr, rt->addrlen);\n"
"            if (!rt->is_server) rt->has_peer = 1;\n"
"            free(host);\n"
"            return;\n"
"        }\n"
"    }\n"
"    struct addrinfo hints;\n"
"    memset(&hints, 0, sizeof hints);\n"
"    hints.ai_family = AF_UNSPEC;\n"
"    hints.ai_socktype = rt->udp ? SOCK_DGRAM : SOCK_STREAM;\n"
"    if (rt->is_server) hints.ai_flags = AI_PASSIVE;\n"
"    struct addrinfo *res = NULL;\n"
"    const char *node = host[0] ? host : NULL;\n"
"    if (getaddrinfo(node, port, &hints, &res) != 0 || !res) {\n"
"        char buf[512];\n"
"        snprintf(buf, sizeof buf, \"could not resolve address \\\"%s\\\"\", addr);\n"
"        free(host);\n"
"        ro_sock_die(\"network\", buf);\n"
"    }\n"
"    memcpy(&rt->addr, res->ai_addr, res->ai_addrlen);\n"
"    rt->addrlen = (socklen_t)res->ai_addrlen;\n"
"    { size_t hlen = strlen(host);\n"
"      if (hlen < sizeof ro_sin_cache_host) {\n"
"          memcpy(ro_sin_cache_host, host, hlen + 1);\n"
"          memcpy(&ro_sin_cache_addr, &rt->addr, rt->addrlen);\n"
"          ro_sin_cache_len = rt->addrlen;\n"
"          ro_sin_cache_valid = 1;\n"
"      } }\n"
"    rt->peerlen = rt->addrlen;\n"
"    memcpy(&rt->peer, &rt->addr, rt->addrlen);\n"
"    if (!rt->is_server) rt->has_peer = 1;\n"
"    freeaddrinfo(res);\n"
"    free(host);\n"
"}\n"
"static void ro_sock_init(RoSock *rt, const char *addr, int udp, int is_server) {\n"
"    memset(rt, 0, sizeof *rt);\n"
"    rt->listen_fd = rt->conn_fd = rt->fd = -1;\n"
"    rt->udp = udp;\n"
"    rt->is_server = is_server;\n"
"    ro_sock_parse_addr(rt, addr ? addr : \"\");\n"
"    if (!rt->is_server && rt->udp) {\n"
"        rt->fd = socket(rt->addr.ss_family, SOCK_DGRAM, 0);\n"
"        if (rt->fd < 0) ro_sock_die_errno(\"network\", \"could not create socket\");\n"
"    }\n"
"    if (rt->is_server) {\n"
"        int fd = socket(rt->addr.ss_family, rt->udp ? SOCK_DGRAM : SOCK_STREAM, 0);\n"
"        if (fd < 0) ro_sock_die_errno(\"network\", \"could not create socket\");\n"
"        int one = 1;\n"
"        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);\n"
"        if (bind(fd, (struct sockaddr *)&rt->addr, rt->addrlen) != 0) {\n"
"            char buf[512];\n"
"            snprintf(buf, sizeof buf, \"could not listen on %s: %s\",\n"
"                     rt->addr_str, strerror(errno));\n"
"            close(fd);\n"
"            ro_sock_die(\"network\", buf);\n"
"        }\n"
"        if (!rt->udp && listen(fd, 16) != 0) {\n"
"            char buf[512];\n"
"            snprintf(buf, sizeof buf, \"could not listen on %s: %s\",\n"
"                     rt->addr_str, strerror(errno));\n"
"            close(fd);\n"
"            ro_sock_die(\"network\", buf);\n"
"        }\n"
"        if (rt->udp) rt->fd = fd;\n"
"        else rt->listen_fd = fd;\n"
"    }\n"
"}\n"
"static int ro_sock_active_fd(RoSock *rt) {\n"
"    if (rt->is_server) return rt->udp ? rt->fd : rt->conn_fd;\n"
"    return rt->fd;\n"
"}\n"
"static void ro_sock_connect(RoSock *rt) {\n"
"    if (rt->udp) { rt->connected = 1; return; }\n"
"    if (rt->fd >= 0) return;\n"
"    int fd = socket(rt->addr.ss_family, SOCK_STREAM, 0);\n"
"    if (fd < 0) ro_sock_die_errno(\"network\", \"could not create socket\");\n"
"    if (connect(fd, (struct sockaddr *)&rt->addr, rt->addrlen) != 0) {\n"
"        char buf[512];\n"
"        snprintf(buf, sizeof buf, \"could not connect to %s: %s\",\n"
"                 rt->addr_str, strerror(errno));\n"
"        close(fd);\n"
"        ro_sock_die(\"network\", buf);\n"
"    }\n"
"    rt->fd = fd;\n"
"    rt->connected = 1;\n"
"}\n"
"static void ro_sock_accept(RoSock *rt) {\n"
"    if (rt->udp) { rt->connected = 1; return; }\n"
"    if (rt->conn_fd >= 0) return;\n"
"    int c = accept(rt->listen_fd, NULL, NULL);\n"
"    if (c < 0) ro_sock_die_errno(\"network\", \"accept failed\");\n"
"    rt->conn_fd = c;\n"
"    rt->connected = 1;\n"
"}\n"
"static void ro_sock_send(RoSock *rt, const char *s) {\n"
"    int fd = ro_sock_active_fd(rt);\n"
"    if (fd < 0) ro_sock_die(\"state\", \"socket is not connected (connect; or accept; first)\");\n"
"    if (!rt->connected && !(rt->udp && rt->has_peer)) {\n"
"        if (rt->udp && rt->is_server && !rt->has_peer)\n"
"            ro_sock_die(\"state\", \"no client has sent anything yet (receive first)\");\n"
"        ro_sock_die(\"state\", \"socket is not connected (connect; or accept; first)\");\n"
"    }\n"
"    size_t len = strlen(s), off = 0;\n"
"    if (rt->udp) {\n"
"        ssize_t n = sendto(fd, s, len, 0, (struct sockaddr *)&rt->peer, rt->peerlen);\n"
"        if (n < 0) ro_sock_die_errno(\"network\", \"send failed\");\n"
"        return;\n"
"    }\n"
"    while (off < len) {\n"
"        ssize_t n = send(fd, s + off, len - off, MSG_NOSIGNAL);\n"
"        if (n < 0) {\n"
"            if (errno == EINTR) continue;\n"
"            ro_sock_die_errno(\"network\", \"send failed\");\n"
"        }\n"
"        off += (size_t)n;\n"
"    }\n"
"}\n"
"static int ro_sock_probe(RoSock *rt) {\n"
"    if (rt->is_server)\n"
"        ro_sock_die(\"state\", \"'probe as ...;' is for clients (inside set_client)\");\n"
"    if (rt->udp)\n"
"        ro_sock_die(\"state\", \"'probe as ...;' needs a TCP client socket (not udp)\");\n"
"    if (rt->connected && rt->fd >= 0) return 1;\n"
"#ifdef _WIN32\n"
"    return 0;\n"
"#else\n"
"    int fd = socket(rt->addr.ss_family, SOCK_STREAM, 0);\n"
"    if (fd < 0) return 0;\n"
"    int flags = fcntl(fd, F_GETFL, 0);\n"
"    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);\n"
"    int r = connect(fd, (struct sockaddr *)&rt->addr, rt->addrlen);\n"
"    int ok = 0;\n"
"    if (r == 0) {\n"
"        ok = 1;\n"
"    } else if (errno == EINPROGRESS) {\n"
"        struct pollfd pfd;\n"
"        pfd.fd = fd;\n"
"        pfd.events = POLLOUT;\n"
"        pfd.revents = 0;\n"
"        int ms = rt->timeout_set ? (int)rt->timeout_ms : 1000;\n"
"        if (poll(&pfd, 1, ms) > 0) {\n"
"            int err = 0;\n"
"            socklen_t elen = sizeof err;\n"
"            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) == 0 && err == 0) ok = 1;\n"
"        }\n"
"    }\n"
"    if (!ok) { close(fd); return 0; }\n"
"    if (flags >= 0) fcntl(fd, F_SETFL, flags);\n"
"    rt->fd = fd;\n"
"    rt->connected = 1;\n"
"    return 1;\n"
"#endif\n"
"}\n"
"static void ro_sock_cleanup(RoSock *rt);\n"
"static int ro_sock_probe_addr(const char *addr, int ms) {\n"
"    RoSock rt;\n"
"    memset(&rt, 0, sizeof rt);\n"
"    rt.listen_fd = rt.conn_fd = rt.fd = -1;\n"
"    ro_sock_parse_addr(&rt, addr);\n"
"    rt.timeout_set = 1;\n"
"    rt.timeout_ms = ms;\n"
"    int ok = ro_sock_probe(&rt);\n"
"    ro_sock_cleanup(&rt);\n"
"    return ok;\n"
"}\n"
"\n"
"static char *ro_sock_recv(RoSock *rt) {\n"
"    int fd = ro_sock_active_fd(rt);\n"
"    if (fd < 0 || (!rt->connected && !(rt->udp && (rt->is_server || rt->has_peer)))) {\n"
"        if (rt->udp && rt->is_server && !rt->connected) {\n"
"            /* a UDP server may receive before accept; */\n"
"        } else {\n"
"            ro_sock_die(\"state\", \"socket is not connected (connect; or accept; first)\");\n"
"        }\n"
"    }\n"
"    char buf[4097];\n"
"    ssize_t n;\n"
"    if (rt->udp) {\n"
"        rt->peerlen = sizeof rt->peer;\n"
"        n = recvfrom(fd, buf, 4096, 0, (struct sockaddr *)&rt->peer, &rt->peerlen);\n"
"        if (n >= 0) rt->has_peer = 1;\n"
"    } else {\n"
"        n = recv(fd, buf, 4096, 0);\n"
"    }\n"
"    if (n < 0) {\n"
"        if (errno == EAGAIN || errno == EWOULDBLOCK)\n"
"            ro_sock_die(\"timeout\", \"receive timed out\");\n"
"        ro_sock_die_errno(\"network\", \"receive failed\");\n"
"    }\n"
"    buf[n] = 0;\n"
"    return ro_str_box(buf);\n"
"}\n"
"static void ro_sock_set_timeout(RoSock *rt, int64_t secs) {\n"
"    if (secs < 0) secs = 0;\n"
"    rt->timeout_secs = secs;\n"
"    rt->timeout_ms = secs * 1000;\n"
"    rt->timeout_set = 1;\n"
"    struct timeval tv;\n"
"    tv.tv_sec = (time_t)secs;\n"
"    tv.tv_usec = 0;\n"
"    int fds[3] = { rt->listen_fd, rt->conn_fd, rt->fd };\n"
"    for (int i = 0; i < 3; i++) {\n"
"        if (fds[i] >= 0) {\n"
"            setsockopt(fds[i], SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);\n"
"            setsockopt(fds[i], SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);\n"
"        }\n"
"    }\n"
"}\n"
"static void ro_sock_close_now(RoSock *rt) {\n"
"    if (rt->conn_fd >= 0) { close(rt->conn_fd); rt->conn_fd = -1; }\n"
"    if (rt->fd >= 0) { close(rt->fd); rt->fd = -1; }\n"
"    if (rt->listen_fd >= 0) { close(rt->listen_fd); rt->listen_fd = -1; }\n"
"    rt->connected = 0;\n"
"}\n"
"static void ro_sock_cleanup(RoSock *rt) {\n"
"    ro_sock_close_now(rt);\n"
"    free(rt->addr_str);\n"
"    rt->addr_str = NULL;\n"
"}\n"
"static char *ro_hostname(void) {\n"
"    char hbuf[256];\n"
"    hbuf[0] = 0;\n"
"    if (gethostname(hbuf, sizeof hbuf - 1) != 0) hbuf[0] = 0;\n"
"    hbuf[sizeof hbuf - 1] = 0;\n"
"    return ro_str_box(hbuf);\n"
"}\n"
;

static const char EM_ESP_PRELUDE[] =
"/* ESP32 device model (esp32 mod). Simulated hardware on the host,\n"
" * mirroring the interpreter implementation in rolang.c: identical\n"
" * state defaults, ranges and error messages/exit codes. */\n"
"#include <time.h>\n"
"typedef struct RoEsp {\n"
"    int pin_mode[40];\n"
"    int pin_level[40];\n"
"    int pin_ext[40];\n"
"    int pin_driven[40];\n"
"    int pwm[40];\n"
"    int analog[40];\n"
"    int dacval[40];\n"
"    int touch[40];\n"
"    double temp;\n"
"    int64_t hall;\n"
"    int wifi_mode;\n"
"    char *bt_name;\n"
"    char *spi_last;\n"
"    int i2c_addr[16];\n"
"    char *i2c_data[16];\n"
"    int i2c_n;\n"
"    int watchdog;\n"
"    int device;\n"
"    char *cam_last;\n"
"} RoEsp;\n"
"static _Noreturn void ro_esp_die(const char *kind, const char *msg) {\n"
"    int code = strcmp(kind, \"range\") == 0 ? 5 : 10;\n"
"    fprintf(stderr, \"error[%s]: %s\\n\", kind, msg);\n"
"    exit(code);\n"
"}\n"
"static void ro_esp_reset(RoEsp *r) {\n"
"    int dev = r->device;\n"
"    free(r->bt_name);\n"
"    free(r->spi_last);\n"
"    free(r->cam_last);\n"
"    for (int i = 0; i < r->i2c_n; i++) free(r->i2c_data[i]);\n"
"    memset(r, 0, sizeof *r);\n"
"    r->device = dev;\n"
"    r->temp = dev == 3 ? 45.0 : 25.0;\n"
"}\n"
"static void ro_esp_pin_check(RoEsp *r, int64_t pin) {\n"
"    int64_t hi = 39;\n"
"    const char *what = \"ESP32 has pins 0-39\";\n"
"    if (r->device == 2) { hi = 19; what = \"Arduino pins are 0-19\"; }\n"
"    else if (r->device == 3) { hi = 27; what = \"Raspberry Pi GPIO pins are 0-27\"; }\n"
"    else if (r->device >= 4) { what = \"Flipper pins are 0-39\"; }\n"
"    if (pin < 0 || pin > hi) {\n"
"        char buf[160];\n"
"        snprintf(buf, sizeof buf, \"pin %lld is out of range (%s)\",\n"
"                 (long long)pin, what);\n"
"        ro_esp_die(\"range\", buf);\n"
"    }\n"
"}\n"
"static void ro_esp_duty_check(int64_t v, const char *what, int64_t lo, int64_t hi) {\n"
"    if (v < lo || v > hi) {\n"
"        char buf[160];\n"
"        snprintf(buf, sizeof buf, \"%s %lld is out of range (%lld-%lld)\",\n"
"                 what, (long long)v, (long long)lo, (long long)hi);\n"
"        ro_esp_die(\"range\", buf);\n"
"    }\n"
"}\n"
"static void ro_esp_wait_ms(int64_t ms) {\n"
"    if (ms <= 0) return;\n"
"    struct timespec ts;\n"
"    ts.tv_sec = (time_t)(ms / 1000);\n"
"    ts.tv_nsec = (long)((ms % 1000) * 1000000L);\n"
"    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) { }\n"
"}\n"
"static void ro_esp_pin_mode(RoEsp *r, int64_t pin, int64_t mode) {\n"
"    ro_esp_pin_check(r, pin);\n"
"    r->pin_mode[pin] = (int)mode;\n"
"    if (mode == 2 && !r->pin_driven[pin]) r->pin_ext[pin] = 1;\n"
"}\n"
"static void ro_esp_write(RoEsp *r, int64_t pin, int64_t level) {\n"
"    ro_esp_pin_check(r, pin);\n"
"    if (r->pin_mode[pin] == 1) r->pin_level[pin] = (int)level;\n"
"    else { r->pin_ext[pin] = (int)level; r->pin_driven[pin] = 1; }\n"
"}\n"
"static int64_t ro_esp_read(RoEsp *r, int64_t pin) {\n"
"    ro_esp_pin_check(r, pin);\n"
"    return r->pin_mode[pin] == 1 ? r->pin_level[pin] : r->pin_ext[pin];\n"
"}\n"
"static void ro_esp_pwm(RoEsp *r, int64_t pin, int64_t duty) {\n"
"    ro_esp_pin_check(r, pin);\n"
"    ro_esp_duty_check(duty, \"pwm duty\", 0, 255);\n"
"    r->pwm[pin] = (int)duty;\n"
"}\n"
"static void ro_esp_set_analog(RoEsp *r, int64_t pin, int64_t v) {\n"
"    ro_esp_pin_check(r, pin);\n"
"    ro_esp_duty_check(v, \"analog value\", 0, 4095);\n"
"    r->analog[pin] = (int)v;\n"
"}\n"
"static int64_t ro_esp_read_analog(RoEsp *r, int64_t pin) {\n"
"    ro_esp_pin_check(r, pin);\n"
"    return r->analog[pin];\n"
"}\n"
"static void ro_esp_set_dac(RoEsp *r, int64_t pin, int64_t v) {\n"
"    ro_esp_pin_check(r, pin);\n"
"    ro_esp_duty_check(v, \"dac value\", 0, 255);\n"
"    r->dacval[pin] = (int)v;\n"
"}\n"
"static void ro_esp_touch(RoEsp *r, int64_t pin, int64_t on) {\n"
"    ro_esp_pin_check(r, pin);\n"
"    r->touch[pin] = on ? 1 : 0;\n"
"}\n"
"static int64_t ro_esp_read_touch(RoEsp *r, int64_t pin) {\n"
"    ro_esp_pin_check(r, pin);\n"
"    return r->touch[pin];\n"
"}\n"
"static void ro_esp_set_temp(RoEsp *r, double v) { r->temp = v; }\n"
"static double ro_esp_get_temp(RoEsp *r) { return r->temp; }\n"
"static void ro_esp_set_hall(RoEsp *r, int64_t v) { r->hall = v; }\n"
"static int64_t ro_esp_get_hall(RoEsp *r) { return r->hall; }\n"
"static void ro_esp_serial_print(const char *s) {\n"
"    fputs(s ? s : \"\", stdout);\n"
"    fputc('\\n', stdout);\n"
"}\n"
"static char *ro_esp_serial_read(void) {\n"
"    char buf[4096];\n"
"    if (!fgets(buf, (int)sizeof buf, stdin)) return ro_str_box(\"\");\n"
"    size_t n = strlen(buf);\n"
"    while (n > 0 && (buf[n - 1] == '\\n' || buf[n - 1] == '\\r')) buf[--n] = 0;\n"
"    return ro_str_box(buf);\n"
"}\n"
"static int ro_esp_i2c_slot(RoEsp *r, int64_t addr, int create, const char *data) {\n"
"    for (int i = 0; i < r->i2c_n; i++)\n"
"        if (r->i2c_addr[i] == (int)addr) return i;\n"
"    if (!create || r->i2c_n >= 16) return -1;\n"
"    int slot = r->i2c_n++;\n"
"    r->i2c_addr[slot] = (int)addr;\n"
"    r->i2c_data[slot] = data ? xstrdup2(data) : NULL;\n"
"    return slot;\n"
"}\n"
"static void ro_esp_i2c_store(RoEsp *r, int64_t addr, const char *data) {\n"
"    int slot = ro_esp_i2c_slot(r, addr, 1, NULL);\n"
"    if (slot >= 0) {\n"
"        free(r->i2c_data[slot]);\n"
"        r->i2c_data[slot] = xstrdup2(data ? data : \"\");\n"
"    }\n"
"}\n"
"static void ro_esp_i2c_sim(RoEsp *r, int64_t addr, const char *data) {\n"
"    ro_esp_i2c_store(r, addr, data);\n"
"}\n"
"static void ro_esp_i2c_send(RoEsp *r, int64_t addr, const char *data) {\n"
"    ro_esp_i2c_store(r, addr, data);\n"
"}\n"
"static char *ro_esp_i2c_recv(RoEsp *r, int64_t addr) {\n"
"    int slot = ro_esp_i2c_slot(r, addr, 0, NULL);\n"
"    const char *data = (slot >= 0 && r->i2c_data[slot]) ? r->i2c_data[slot] : \"\";\n"
"    return ro_str_box(data);\n"
"}\n"
"static void ro_esp_spi_send(RoEsp *r, const char *data) {\n"
"    free(r->spi_last);\n"
"    r->spi_last = xstrdup2(data ? data : \"\");\n"
"}\n"
"static char *ro_esp_spi_recv(RoEsp *r) {\n"
"    return ro_str_box(r->spi_last ? r->spi_last : \"\");\n"
"}\n"
"static void ro_esp_wifi_connect(RoEsp *r) { r->wifi_mode = 1; }\n"
"static void ro_esp_wifi_hotspot(RoEsp *r) { r->wifi_mode = 2; }\n"
"static void ro_esp_wifi_disconnect(RoEsp *r) { r->wifi_mode = 0; }\n"
"static const char *ro_esp_wifi_status(RoEsp *r) {\n"
"    return r->wifi_mode == 1 ? \"connected\" :\n"
"           r->wifi_mode == 2 ? \"hotspot\" : \"offline\";\n"
"}\n"
"static void ro_esp_bt_advertise(RoEsp *r, const char *name) {\n"
"    free(r->bt_name);\n"
"    r->bt_name = xstrdup2(name ? name : \"\");\n"
"}\n"
"static char *ro_esp_bt_name(RoEsp *r) {\n"
"    return ro_str_box(r->bt_name ? r->bt_name : \"\");\n"
"}\n"
"static void ro_esp_serial_print_int(int64_t v) { printf(\"%lld\\n\", (long long)v); }\n"
"static void ro_esp_serial_print_double(double v) { printf(\"%.15g\\n\", v); }\n"
"static void ro_esp_serial_print_char(int64_t cp) {\n"
"    unsigned char pb[5]; int pn = 0;\n"
"    if (cp < 0x80) pb[pn++] = (unsigned char)cp;\n"
"    else if (cp < 0x800) { pb[pn++] = (unsigned char)(0xC0 | (cp >> 6)); pb[pn++] = (unsigned char)(0x80 | (cp & 0x3F)); }\n"
"    else if (cp < 0x10000) { pb[pn++] = (unsigned char)(0xE0 | (cp >> 12)); pb[pn++] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F)); pb[pn++] = (unsigned char)(0x80 | (cp & 0x3F)); }\n"
"    else { pb[pn++] = (unsigned char)(0xF0 | (cp >> 18)); pb[pn++] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F)); pb[pn++] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F)); pb[pn++] = (unsigned char)(0x80 | (cp & 0x3F)); }\n"
"    fwrite(pb, 1, (size_t)pn, stdout); fputc('\\n', stdout);\n"
"}\n"
"static void ro_esp_camera_capture(RoEsp *r, const char *name) {\n"
"    free(r->cam_last);\n"
"    r->cam_last = xstrdup2(name ? name : \"\");\n"
"}\n"
"static char *ro_esp_camera_last(RoEsp *r) { return ro_str_box(r->cam_last ? r->cam_last : \"\"); }\n"
;

static const char EM_DATA_PRELUDE[] =
"/* Data file system (data_file_system import, SPEC 10.34). Messages,\n"
" * exit codes and formatting mirror the interpreter in rolang.c. */\n"
"#include <stdarg.h>\n"
"#include <dirent.h>\n"
"typedef struct RoDataTable {\n"
"    char *name;\n"
"    char **cols; int ncols, cols_cap;\n"
"    char ***cells;\n"
"    int nrows, rows_cap;\n"
"} RoDataTable;\n"
"typedef struct RoData {\n"
"    int64_t refcount;\n"
"    int kind; /* 0 table, 1 regression, 2 classifier */\n"
"    RoDataTable *tab;\n"
"    double slope, intercept, score;\n"
"    char **feat_cols; int nfeat;\n"
"    char **labels; double *centroids; int nlabels, labels_cap;\n"
"} RoData;\n"
"enum { RD_AGG_TOTAL = 0, RD_AGG_AVERAGE, RD_AGG_MINIMUM, RD_AGG_MAXIMUM, RD_AGG_MEDIAN, RD_AGG_COUNT };\n"
"enum { RD_CHART_BAR = 0, RD_CHART_LINE, RD_CHART_SCATTER, RD_CHART_PIE, RD_CHART_HIST, RD_CHART_BOX, RD_CHART_HEAT };\n"
"static _Noreturn void ro_data_die(const char *kind, const char *msg) {\n"
"    int code = strcmp(kind, \"file\") == 0 ? 2 : strcmp(kind, \"type\") == 0 ? 4 :\n"
"               strcmp(kind, \"range\") == 0 ? 5 : strcmp(kind, \"parse\") == 0 ? 6 :\n"
"               strcmp(kind, \"math\") == 0 ? 12 : 10;\n"
"    fprintf(stderr, \"error[%s]: %s\\n\", kind, msg);\n"
"    exit(code);\n"
"}\n"
"static _Noreturn void ro_data_fail(const char *kind, const char *fmt, ...) {\n"
"    char buf[1024];\n"
"    va_list ap; va_start(ap, fmt);\n"
"    vsnprintf(buf, sizeof buf, fmt, ap);\n"
"    va_end(ap);\n"
"    ro_data_die(kind, buf);\n"
"}\n"
"static const char *ro_data_agg_name(int agg) {\n"
"    switch (agg) {\n"
"        case RD_AGG_AVERAGE: return \"average\";\n"
"        case RD_AGG_MINIMUM: return \"minimum\";\n"
"        case RD_AGG_MAXIMUM: return \"maximum\";\n"
"        case RD_AGG_MEDIAN: return \"median\";\n"
"        case RD_AGG_COUNT: return \"count\";\n"
"        default: return \"total\";\n"
"    }\n"
"}\n"
"static RoDataTable *ro_data_new_table(const char *name) {\n"
"    RoDataTable *t = xmalloc(sizeof(RoDataTable));\n"
"    memset(t, 0, sizeof *t);\n"
"    t->name = xstrdup2(name ? name : \"\");\n"
"    return t;\n"
"}\n"
"static void ro_data_free_table(RoDataTable *t) {\n"
"    if (!t) return;\n"
"    free(t->name);\n"
"    for (int i = 0; i < t->ncols; i++) free(t->cols[i]);\n"
"    free(t->cols);\n"
"    for (int r = 0; r < t->nrows; r++) {\n"
"        for (int c = 0; c < t->ncols; c++) free(t->cells[r][c]);\n"
"        free(t->cells[r]);\n"
"    }\n"
"    free(t->cells);\n"
"    free(t);\n"
"}\n"
"static RoData *ro_data_box_new(RoDataTable *tab) {\n"
"    RoData *b = xmalloc(sizeof(RoData));\n"
"    memset(b, 0, sizeof *b);\n"
"    b->refcount = 1;\n"
"    b->tab = tab;\n"
"    return b;\n"
"}\n"
"static void ro_data_release(void *p) {\n"
"    RoData *d = (RoData *)p;\n"
"    if (!d) return;\n"
"    if (--d->refcount > 0) return;\n"
"    ro_data_free_table(d->tab);\n"
"    for (int i = 0; i < d->nfeat; i++) free(d->feat_cols[i]);\n"
"    free(d->feat_cols);\n"
"    for (int i = 0; i < d->nlabels; i++) free(d->labels[i]);\n"
"    free(d->labels);\n"
"    free(d->centroids);\n"
"    free(d);\n"
"}\n"
"static void ro_fmt_table(StrBuf *sb, const void *p) {\n"
"    const RoData *d = (const RoData *)p;\n"
"    char buf[128];\n"
"    if (d && d->kind == 1)\n"
"        snprintf(buf, sizeof buf, \"<model regression slope=%.15g intercept=%.15g>\", d->slope, d->intercept);\n"
"    else if (d && d->kind == 2)\n"
"        snprintf(buf, sizeof buf, \"<model classifier labels=%d>\", d->nlabels);\n"
"    else if (d && d->tab)\n"
"        snprintf(buf, sizeof buf, \"<table %d rows x %d cols>\", d->tab->nrows, d->tab->ncols);\n"
"    else\n"
"        snprintf(buf, sizeof buf, \"<table empty>\");\n"
"    sb_puts(sb, buf);\n"
"}\n"
"static RoVal ro_box_table(RoData *d) {\n"
"    RoVal v; v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"table\"; v.ptr = d; v.fmt = (void (*)(StrBuf *, const void *))ro_fmt_table;\n"
"    return v;\n"
"}\n"
"static void ro_data_ensure_row_cap(RoDataTable *t, int need) {\n"
"    if (need <= t->rows_cap) return;\n"
"    int nc = t->rows_cap ? t->rows_cap * 2 : 16;\n"
"    while (nc < need) nc *= 2;\n"
"    t->cells = xrealloc(t->cells, sizeof(char **) * (size_t)nc);\n"
"    t->rows_cap = nc;\n"
"}\n"
"static void ro_data_add_col(RoDataTable *t, const char *name) {\n"
"    if (t->ncols >= t->cols_cap) {\n"
"        t->cols_cap = t->cols_cap ? t->cols_cap * 2 : 8;\n"
"        t->cols = xrealloc(t->cols, sizeof(char *) * (size_t)t->cols_cap);\n"
"    }\n"
"    int c = t->ncols++;\n"
"    t->cols[c] = xstrdup2(name);\n"
"    for (int r = 0; r < t->nrows; r++) {\n"
"        t->cells[r] = xrealloc(t->cells[r], sizeof(char *) * (size_t)t->ncols);\n"
"        t->cells[r][c] = xstrdup2(\"\");\n"
"    }\n"
"}\n"
"static char **ro_data_new_row(RoDataTable *t) {\n"
"    ro_data_ensure_row_cap(t, t->nrows + 1);\n"
"    char **row = xmalloc(sizeof(char *) * (size_t)(t->ncols > 0 ? t->ncols : 1));\n"
"    for (int c = 0; c < t->ncols; c++) row[c] = xstrdup2(\"\");\n"
"    t->cells[t->nrows++] = row;\n"
"    return row;\n"
"}\n"
"static void ro_data_set_cell(RoDataTable *t, int r, int c, const char *text) {\n"
"    free(t->cells[r][c]);\n"
"    t->cells[r][c] = xstrdup2(text ? text : \"\");\n"
"}\n"
"static RoDataTable *ro_data_clone(const RoDataTable *t) {\n"
"    RoDataTable *n = ro_data_new_table(t->name);\n"
"    for (int c = 0; c < t->ncols; c++) ro_data_add_col(n, t->cols[c]);\n"
"    for (int r = 0; r < t->nrows; r++) {\n"
"        char **row = ro_data_new_row(n);\n"
"        for (int c = 0; c < t->ncols; c++) {\n"
"            free(row[c]);\n"
"            row[c] = xstrdup2(t->cells[r][c]);\n"
"        }\n"
"    }\n"
"    return n;\n"
"}\n"
"static int ro_data_find_col(const RoDataTable *t, const char *name) {\n"
"    for (int c = 0; c < t->ncols; c++)\n"
"        if (strcmp(t->cols[c], name) == 0) return c;\n"
"    return -1;\n"
"}\n"
"static int ro_data_col_or_die(const RoDataTable *t, const char *name) {\n"
"    int c = ro_data_find_col(t, name);\n"
"    if (c >= 0) return c;\n"
"    StrBuf sb = {0};\n"
"    sb_puts(&sb, \"table has no column \\\"\");\n"
"    sb_puts(&sb, name);\n"
"    sb_puts(&sb, \"\\\" (columns:\");\n"
"    for (int i = 0; i < t->ncols; i++) {\n"
"        sb_puts(&sb, i ? \", \" : \" \");\n"
"        sb_puts(&sb, t->cols[i]);\n"
"    }\n"
"    if (t->ncols == 0) sb_puts(&sb, \" none\");\n"
"    sb_putc(&sb, 41);\n"
"    ro_data_die(\"range\", sb.buf ? sb.buf : \"table has no columns\");\n"
"    return -1;\n"
"}\n"
"static int ro_data_is_num(const char *text, double *out) {\n"
"    if (!text) return 0;\n"
"    while (*text == 32 || *text == 9) text++;\n"
"    if (!*text) return 0;\n"
"    char *end = NULL;\n"
"    double v = strtod(text, &end);\n"
"    if (end == text) return 0;\n"
"    while (*end == 32 || *end == 9 || *end == 13) end++;\n"
"    if (*end != 0 || !isfinite(v)) return 0;\n"
"    if (out) *out = v;\n"
"    return 1;\n"
"}\n"
"static char *ro_data_fmt_num(double v) {\n"
"    char buf[64];\n"
"    if (v == 0) v = 0;\n"
"    snprintf(buf, sizeof buf, \"%.15g\", v);\n"
"    return xstrdup2(buf);\n"
"}\n"
"static char *ro_data_fmt_axis(double v) {\n"
"    char buf[64];\n"
"    if (v == 0) v = 0;\n"
"    snprintf(buf, sizeof buf, \"%.4g\", v);\n"
"    return xstrdup2(buf);\n"
"}\n"
"static char *ro_data_text_i64(int64_t v) {\n"
"    char buf[40];\n"
"    snprintf(buf, sizeof buf, \"%lld\", (long long)v);\n"
"    return xstrdup2(buf);\n"
"}\n"
"static char *ro_data_text_f64(double v) { return ro_data_fmt_num(v); }\n"
"static char *ro_data_text_bool(int v) { return xstrdup2(v ? \"true\" : \"false\"); }\n"
"static char *ro_data_text_str(const char *s) { return xstrdup2(s ? s : \"\"); }\n"
"static int ro_data_cmp_double(const void *a, const void *b) {\n"
"    double x = *(const double *)a, y = *(const double *)b;\n"
"    return (x > y) - (x < y);\n"
"}\n"
"static double *ro_data_collect_nums(const RoDataTable *t, int col, int *out_n) {\n"
"    double *vals = xmalloc(sizeof(double) * (size_t)(t->nrows > 0 ? t->nrows : 1));\n"
"    int n = 0;\n"
"    double v;\n"
"    for (int r = 0; r < t->nrows; r++)\n"
"        if (ro_data_is_num(t->cells[r][col], &v)) vals[n++] = v;\n"
"    *out_n = n;\n"
"    return vals;\n"
"}\n"
"static double *ro_data_sorted_nums(const RoDataTable *t, int col, int *out_n) {\n"
"    double *vals = ro_data_collect_nums(t, col, out_n);\n"
"    qsort(vals, (size_t)*out_n, sizeof(double), ro_data_cmp_double);\n"
"    return vals;\n"
"}\n"
"static double ro_data_quantile_of(double *sorted, int n, double q) {\n"
"    if (n == 1) return sorted[0];\n"
"    double pos = q * (double)(n - 1);\n"
"    int lo = (int)floor(pos), hi = (int)ceil(pos);\n"
"    if (lo == hi) return sorted[lo];\n"
"    return sorted[lo] + (sorted[hi] - sorted[lo]) * (pos - (double)lo);\n"
"}\n"
"static double ro_data_mean_of(const double *vals, int n) {\n"
"    double s = 0;\n"
"    for (int i = 0; i < n; i++) s += vals[i];\n"
"    return s / (double)n;\n"
"}\n"
"static double ro_data_std_of(const double *vals, int n, double mean) {\n"
"    double s = 0;\n"
"    for (int i = 0; i < n; i++) { double d = vals[i] - mean; s += d * d; }\n"
"    return sqrt(s / (double)n);\n"
"}\n"
"static double ro_data_agg_value(const double *vals, int n, int agg) {\n"
"    if (agg == RD_AGG_TOTAL) {\n"
"        double s = 0;\n"
"        for (int i = 0; i < n; i++) s += vals[i];\n"
"        return s;\n"
"    }\n"
"    if (agg == RD_AGG_AVERAGE) return ro_data_mean_of(vals, n);\n"
"    if (agg == RD_AGG_MINIMUM) {\n"
"        double m = vals[0];\n"
"        for (int i = 1; i < n; i++) if (vals[i] < m) m = vals[i];\n"
"        return m;\n"
"    }\n"
"    if (agg == RD_AGG_MAXIMUM) {\n"
"        double m = vals[0];\n"
"        for (int i = 1; i < n; i++) if (vals[i] > m) m = vals[i];\n"
"        return m;\n"
"    }\n"
"    double *sorted = xmalloc(sizeof(double) * (size_t)(n > 0 ? n : 1));\n"
"    memcpy(sorted, vals, sizeof(double) * (size_t)n);\n"
"    qsort(sorted, (size_t)n, sizeof(double), ro_data_cmp_double);\n"
"    double out = agg == RD_AGG_MEDIAN ? ro_data_quantile_of(sorted, n, 0.5) : 0;\n"
"    free(sorted);\n"
"    return out;\n"
"}\n"
"static double ro_data_agg1(RoData *d, const char *colname, int agg) {\n"
"    RoDataTable *t = d->tab;\n"
"    int c = ro_data_col_or_die(t, colname);\n"
"    int n = 0;\n"
"    double *vals = ro_data_collect_nums(t, c, &n);\n"
"    if (n == 0) {\n"
"        free(vals);\n"
"        ro_data_fail(\"state\", \"column \\\"%s\\\" has no numeric values\", colname);\n"
"    }\n"
"    double out;\n"
"    if (agg == RD_AGG_AVERAGE) out = ro_data_mean_of(vals, n);\n"

"    else out = ro_data_agg_value(vals, n, agg);\n"
"    free(vals);\n"
"    return out;\n"
"}\n"
"static double ro_data_stddev(RoData *d, const char *colname) {\n"
"    RoDataTable *t = d->tab;\n"
"    int c = ro_data_col_or_die(t, colname);\n"
"    int n = 0;\n"
"    double *vals = ro_data_collect_nums(t, c, &n);\n"
"    if (n == 0) {\n"
"        free(vals);\n"
"        ro_data_fail(\"state\", \"column \\\"%s\\\" has no numeric values\", colname);\n"
"    }\n"
"    double out = ro_data_std_of(vals, n, ro_data_mean_of(vals, n));\n"
"    free(vals);\n"
"    return out;\n"
"}\n"
"static double ro_data_quantile(RoData *d, const char *colname, double q) {\n"
"    if (q < 0 || q > 1)\n"
"        ro_data_fail(\"range\", \"quantile must be between 0 and 1, got %.15g\", q);\n"
"    RoDataTable *t = d->tab;\n"
"    int c = ro_data_col_or_die(t, colname);\n"
"    int n = 0;\n"
"    double *sorted = ro_data_sorted_nums(t, c, &n);\n"
"    if (n == 0) {\n"
"        free(sorted);\n"
"        ro_data_fail(\"state\", \"column \\\"%s\\\" has no numeric values\", colname);\n"
"    }\n"
"    double out = ro_data_quantile_of(sorted, n, q);\n"
"    free(sorted);\n"
"    return out;\n"
"}\n"
"static double ro_data_correlation(RoData *d, const char *name_a, const char *name_b) {\n"
"    RoDataTable *t = d->tab;\n"
"    int ca = ro_data_col_or_die(t, name_a);\n"
"    int cb = ro_data_col_or_die(t, name_b);\n"
"    double sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;\n"
"    int n = 0;\n"
"    for (int r = 0; r < t->nrows; r++) {\n"
"        double x, y;\n"
"        if (!ro_data_is_num(t->cells[r][ca], &x) || !ro_data_is_num(t->cells[r][cb], &y)) continue;\n"
"        sx += x; sy += y; sxx += x * x; syy += y * y; sxy += x * y;\n"
"        n++;\n"
"    }\n"
"    if (n < 2)\n"
"        ro_data_fail(\"state\", \"correlation between \\\"%s\\\" and \\\"%s\\\" needs at least 2 numeric rows, got %d\", name_a, name_b, n);\n"
"    double mx = sx / n, my = sy / n;\n"
"    double cov = sxy / n - mx * my;\n"
"    double vx = sxx / n - mx * mx, vy = syy / n - my * my;\n"
"    if (vx <= 0 || vy <= 0)\n"
"        ro_data_fail(\"state\", \"correlation between \\\"%s\\\" and \\\"%s\\\" is undefined (a column has no variance)\", name_a, name_b);\n"
"    return cov / sqrt(vx * vy);\n"
"}\n"
"static int ro_data_col_is_numeric(const RoDataTable *t, int col) {\n"
"    int any = 0;\n"
"    for (int r = 0; r < t->nrows; r++) {\n"
"        const char *cell = t->cells[r][col];\n"
"        if (!cell[0]) continue;\n"
"        double v;\n"
"        if (!ro_data_is_num(cell, &v)) return 0;\n"
"        any = 1;\n"
"    }\n"
"    return any;\n"
"}\n"
"static RoDataTable *ro_data_describe_table(const RoDataTable *t) {\n"
"    RoDataTable *out = ro_data_new_table(\"\");\n"
"    const char *cols[7] = { \"column\", \"count\", \"mean\", \"std\", \"min\", \"max\", \"median\" };\n"
"    for (int i = 0; i < 7; i++) ro_data_add_col(out, cols[i]);\n"
"    for (int c = 0; c < t->ncols; c++) {\n"
"        if (!ro_data_col_is_numeric(t, c)) continue;\n"
"        int n = 0;\n"
"        double *vals = ro_data_collect_nums(t, c, &n);\n"
"        double *sorted = xmalloc(sizeof(double) * (size_t)(n > 0 ? n : 1));\n"
"        memcpy(sorted, vals, sizeof(double) * (size_t)n);\n"
"        qsort(sorted, (size_t)n, sizeof(double), ro_data_cmp_double);\n"
"        double mean = ro_data_mean_of(vals, n);\n"
"        double std = ro_data_std_of(vals, n, mean);\n"
"        ro_data_new_row(out);\n"
"        int orow = out->nrows - 1;\n"
"        char buf[64];\n"
"        snprintf(buf, sizeof buf, \"%d\", n);\n"
"        ro_data_set_cell(out, orow, 0, t->cols[c]);\n"
"        ro_data_set_cell(out, orow, 1, buf);\n"
"        char *txt;\n"
"        txt = ro_data_fmt_num(mean); ro_data_set_cell(out, orow, 2, txt); free(txt);\n"
"        txt = ro_data_fmt_num(std); ro_data_set_cell(out, orow, 3, txt); free(txt);\n"
"        txt = ro_data_fmt_num(sorted[0]); ro_data_set_cell(out, orow, 4, txt); free(txt);\n"
"        txt = ro_data_fmt_num(sorted[n - 1]); ro_data_set_cell(out, orow, 5, txt); free(txt);\n"
"        txt = ro_data_fmt_num(ro_data_quantile_of(sorted, n, 0.5)); ro_data_set_cell(out, orow, 6, txt); free(txt);\n"
"        free(vals);\n"
"        free(sorted);\n"
"    }\n"
"    return out;\n"
"}\n"
"static RoDataTable *ro_data_describe_col(const RoDataTable *t, const char *colname) {\n"
"    int col = ro_data_col_or_die(t, colname);\n"
"    int n = 0;\n"
"    double *vals = ro_data_collect_nums(t, col, &n);\n"
"    if (n == 0)\n"
"        ro_data_fail(\"state\", \"column \\\"%s\\\" has no numeric values\", colname);\n"
"    double *sorted = xmalloc(sizeof(double) * (size_t)n);\n"
"    memcpy(sorted, vals, sizeof(double) * (size_t)n);\n"
"    qsort(sorted, (size_t)n, sizeof(double), ro_data_cmp_double);\n"
"    double mean = ro_data_mean_of(vals, n);\n"
"    double std = ro_data_std_of(vals, n, mean);\n"
"    RoDataTable *out = ro_data_new_table(\"\");\n"
"    ro_data_add_col(out, \"metric\");\n"
"    ro_data_add_col(out, \"value\");\n"
"    const char *metrics[8] = { \"count\", \"mean\", \"std\", \"min\", \"max\", \"median\", \"q1\", \"q3\" };\n"
"    double mvals[8];\n"
"    mvals[0] = 0; mvals[1] = mean; mvals[2] = std; mvals[3] = sorted[0];\n"
"    mvals[4] = sorted[n - 1]; mvals[5] = ro_data_quantile_of(sorted, n, 0.5);\n"
"    mvals[6] = ro_data_quantile_of(sorted, n, 0.25); mvals[7] = ro_data_quantile_of(sorted, n, 0.75);\n"
"    for (int i = 0; i < 8; i++) {\n"
"        ro_data_new_row(out);\n"
"        int r = out->nrows - 1;\n"
"        ro_data_set_cell(out, r, 0, metrics[i]);\n"
"        if (i == 0) {\n"
"            char buf[40];\n"
"            snprintf(buf, sizeof buf, \"%d\", n);\n"
"            ro_data_set_cell(out, r, 1, buf);\n"
"        } else {\n"
"            char *txt = ro_data_fmt_num(mvals[i]);\n"
"            ro_data_set_cell(out, r, 1, txt);\n"
"            free(txt);\n"
"        }\n"
"    }\n"
"    free(vals);\n"
"    free(sorted);\n"
"    return out;\n"
"}\n"
"static int ro_data_cell_cmp(const char *a, const char *b) {\n"
"    double x, y;\n"
"    int na = ro_data_is_num(a, &x), nb = ro_data_is_num(b, &y);\n"
"    if (na && nb) return (x > y) - (x < y);\n"
"    if (na) return -1;\n"
"    if (nb) return 1;\n"
"    return strcmp(a ? a : \"\", b ? b : \"\");\n"
"}\n"
"static void ro_data_msort(char ***rows, char ***tmp, int lo, int hi, int col, int desc) {\n"
"    if (hi - lo < 2) return;\n"
"    int mid = lo + (hi - lo) / 2;\n"
"    ro_data_msort(rows, tmp, lo, mid, col, desc);\n"
"    ro_data_msort(rows, tmp, mid, hi, col, desc);\n"
"    int i = lo, j = mid, k = lo;\n"
"    while (i < mid && j < hi) {\n"
"        int cmp = ro_data_cell_cmp(rows[i][col], rows[j][col]);\n"
"        if (desc) cmp = -cmp;\n"
"        if (cmp <= 0) tmp[k++] = rows[i++];\n"
"        else tmp[k++] = rows[j++];\n"
"    }\n"
"    while (i < mid) tmp[k++] = rows[i++];\n"
"    while (j < hi) tmp[k++] = rows[j++];\n"
"    for (int t = lo; t < hi; t++) rows[t] = tmp[t];\n"
"}\n"
"static RoDataTable *ro_data_sort(const RoDataTable *src, const char *colname, int desc) {\n"
"    int c = ro_data_col_or_die(src, colname);\n"
"    RoDataTable *out = ro_data_clone(src);\n"
"    if (out->nrows >= 2) {\n"
"        char ***tmp = xmalloc(sizeof(char **) * (size_t)out->nrows);\n"
"        ro_data_msort(out->cells, tmp, 0, out->nrows, c, desc);\n"
"        free(tmp);\n"
"    }\n"
"    return out;\n"
"}\n"
"static int ro_data_rows_equal(char **a, char **b, int ncols) {\n"
"    for (int c = 0; c < ncols; c++)\n"
"        if (strcmp(a[c], b[c]) != 0) return 0;\n"
"    return 1;\n"
"}\n"
"static unsigned long ro_data_row_hash(char **row, int ncols) {\n"
"    unsigned long h = 1469598103934665603UL;\n"
"    for (int c = 0; c < ncols; c++)\n"
"        for (const unsigned char *p = (const unsigned char *)row[c]; *p; p++) {\n"
"            h ^= *p;\n"
"            h *= 1099511628211UL;\n"
"        }\n"
"    return h;\n"
"}\n"
"static RoDataTable *ro_data_dedup(const RoDataTable *src) {\n"
"    RoDataTable *out = ro_data_new_table(src->name);\n"
"    for (int c = 0; c < src->ncols; c++) ro_data_add_col(out, src->cols[c]);\n"
"    int cap = 16;\n"
"    while (cap < src->nrows * 2 + 16) cap *= 2;\n"
"    int *slots = xmalloc(sizeof(int) * (size_t)cap);\n"
"    for (int i = 0; i < cap; i++) slots[i] = -1;\n"
"    unsigned long mask = (unsigned long)(cap - 1);\n"
"    for (int r = 0; r < src->nrows; r++) {\n"
"        unsigned long h = ro_data_row_hash(src->cells[r], src->ncols) & mask;\n"
"        int dup = 0;\n"
"        while (slots[h] >= 0) {\n"
"            if (ro_data_rows_equal(src->cells[slots[h]], src->cells[r], src->ncols)) { dup = 1; break; }\n"
"            h = (h + 1) & mask;\n"
"        }\n"
"        if (dup) continue;\n"
"        slots[h] = r;\n"
"        char **row = ro_data_new_row(out);\n"
"        for (int c = 0; c < src->ncols; c++) {\n"
"            free(row[c]);\n"
"            row[c] = xstrdup2(src->cells[r][c]);\n"
"        }\n"
"    }\n"
"    free(slots);\n"
"    return out;\n"
"}\n"
"static RoDataTable *ro_data_summarize(const RoDataTable *t, const char *group_col,\n"
"                                      char **agg_cols, int *agg_kinds, int naggs) {\n"
"    int gcol = ro_data_col_or_die(t, group_col);\n"
"    int *agg_idx = xmalloc(sizeof(int) * (size_t)(naggs > 0 ? naggs : 1));\n"
"    for (int i = 0; i < naggs; i++) agg_idx[i] = ro_data_col_or_die(t, agg_cols[i]);\n"
"    char **keys = NULL;\n"
"    int nkeys = 0, keys_cap = 0;\n"
"    for (int r = 0; r < t->nrows; r++) {\n"
"        const char *key = t->cells[r][gcol];\n"
"        int found = 0;\n"
"        for (int k = 0; k < nkeys; k++)\n"
"            if (strcmp(keys[k], key) == 0) { found = 1; break; }\n"
"        if (!found) {\n"
"            if (nkeys >= keys_cap) {\n"
"                keys_cap = keys_cap ? keys_cap * 2 : 8;\n"
"                keys = xrealloc(keys, sizeof(char *) * (size_t)keys_cap);\n"
"            }\n"
"            keys[nkeys++] = xstrdup2(key);\n"
"        }\n"
"    }\n"
"    RoDataTable *out = ro_data_new_table(\"\");\n"
"    ro_data_add_col(out, group_col);\n"
"    for (int i = 0; i < naggs; i++) {\n"
"        char namebuf[256];\n"
"        snprintf(namebuf, sizeof namebuf, \"%s_%s\", agg_cols[i], ro_data_agg_name(agg_kinds[i]));\n"
"        ro_data_add_col(out, namebuf);\n"
"    }\n"
"    for (int k = 0; k < nkeys; k++) {\n"
"        ro_data_new_row(out);\n"
"        int orow = out->nrows - 1;\n"
"        ro_data_set_cell(out, orow, 0, keys[k]);\n"
"        int count = 0;\n"
"        for (int r = 0; r < t->nrows; r++)\n"
"            if (strcmp(t->cells[r][gcol], keys[k]) == 0) count++;\n"
"        for (int i = 0; i < naggs; i++) {\n"
"            int outcol = i + 1;\n"
"            if (agg_kinds[i] == RD_AGG_COUNT) {\n"
"                char buf[40];\n"
"                snprintf(buf, sizeof buf, \"%d\", count);\n"
"                ro_data_set_cell(out, orow, outcol, buf);\n"
"                continue;\n"
"            }\n"
"            double *vals = xmalloc(sizeof(double) * (size_t)(count > 0 ? count : 1));\n"
"            int n = 0;\n"
"            for (int r = 0; r < t->nrows; r++) {\n"
"                if (strcmp(t->cells[r][gcol], keys[k]) != 0) continue;\n"
"                double v;\n"
"                if (ro_data_is_num(t->cells[r][agg_idx[i]], &v)) vals[n++] = v;\n"
"            }\n"
"            if (n > 0) {\n"
"                char *txt = ro_data_fmt_num(ro_data_agg_value(vals, n, agg_kinds[i]));\n"
"                ro_data_set_cell(out, orow, outcol, txt);\n"
"                free(txt);\n"
"            }\n"
"            free(vals);\n"
"        }\n"
"    }\n"
"    for (int k = 0; k < nkeys; k++) free(keys[k]);\n"
"    free(keys);\n"
"    free(agg_idx);\n"
"    return out;\n"
"}\n"
"static RoData *ro_data_fit_line(RoData *d, const char *xname, const char *yname) {\n"
"    RoDataTable *t = d->tab;\n"
"    int cx = ro_data_col_or_die(t, xname);\n"
"    int cy = ro_data_col_or_die(t, yname);\n"
"    double sx = 0, sy = 0, sxx = 0, sxy = 0;\n"
"    int n = 0;\n"
"    for (int r = 0; r < t->nrows; r++) {\n"
"        double x, y;\n"
"        if (!ro_data_is_num(t->cells[r][cx], &x) || !ro_data_is_num(t->cells[r][cy], &y)) continue;\n"
"        sx += x; sy += y; sxx += x * x; sxy += x * y;\n"
"        n++;\n"
"    }\n"
"    if (n < 2)\n"
"        ro_data_fail(\"state\", \"fit line needs at least 2 numeric rows, got %d\", n);\n"
"    double mx = sx / n, my = sy / n;\n"
"    double varx = sxx / n - mx * mx;\n"
"    if (varx <= 0)\n"
"        ro_data_fail(\"state\", \"fit line x column \\\"%s\\\" has no variance\", xname);\n"
"    double slope = (sxy / n - mx * my) / varx;\n"
"    double intercept = my - slope * mx;\n"
"    double ss_res = 0, ss_tot = 0;\n"
"    for (int r = 0; r < t->nrows; r++) {\n"
"        double x, y;\n"
"        if (!ro_data_is_num(t->cells[r][cx], &x) || !ro_data_is_num(t->cells[r][cy], &y)) continue;\n"
"        double pred = slope * x + intercept;\n"
"        ss_res += (y - pred) * (y - pred);\n"
"        ss_tot += (y - my) * (y - my);\n"
"    }\n"
"    double score = ss_tot == 0 ? (ss_res == 0 ? 1.0 : 0.0) : 1.0 - ss_res / ss_tot;\n"
"    RoData *b = ro_data_box_new(NULL);\n"
"    b->kind = 1;\n"
"    b->slope = slope;\n"
"    b->intercept = intercept;\n"
"    b->score = score;\n"
"    return b;\n"
"}\n"
"static double ro_data_predict(RoData *m, double x) {\n"
"    if (!m || m->kind != 1)\n"
"        ro_data_die(\"type\", \"'predict' needs a regression model (fit it first with fit line ...)\");\n"
"    return m->slope * x + m->intercept;\n"
"}\n"
"static int64_t ro_data_rows(RoData *d) {\n"
"    if (!d || d->kind != 0 || !d->tab)\n"
"        ro_data_die(\"type\", \"model has no field 'rows' (model fields: slope, intercept, score)\");\n"
"    return d->tab->nrows;\n"
"}\n"
"static int64_t ro_data_cols(RoData *d) {\n"
"    if (!d || d->kind != 0 || !d->tab)\n"
"        ro_data_die(\"type\", \"model has no field 'cols' (model fields: slope, intercept, score)\");\n"
"    return d->tab->ncols;\n"
"}\n"
"static double ro_data_slope(RoData *d) {\n"
"    if (!d || d->kind != 1)\n"
"        ro_data_die(\"type\", \"table has no field 'slope' (table fields: rows, cols; fitted-model fields: slope, intercept, score)\");\n"
"    return d->slope;\n"
"}\n"
"static double ro_data_intercept(RoData *d) {\n"
"    if (!d || d->kind != 1)\n"
"        ro_data_die(\"type\", \"table has no field 'intercept' (table fields: rows, cols; fitted-model fields: slope, intercept, score)\");\n"
"    return d->intercept;\n"
"}\n"
"static double ro_data_score(RoData *d) {\n"
"    if (!d || d->kind != 1)\n"
"        ro_data_die(\"type\", \"table has no field 'score' (table fields: rows, cols; fitted-model fields: slope, intercept, score)\");\n"
"    return d->score;\n"
"}\n"
"static RoData *ro_data_teach(RoData *d, char **feat_names, int nfeat, const char *label_name) {\n"
"    RoDataTable *t = d->tab;\n"
"    int *fidx = xmalloc(sizeof(int) * (size_t)(nfeat > 0 ? nfeat : 1));\n"
"    for (int i = 0; i < nfeat; i++) fidx[i] = ro_data_col_or_die(t, feat_names[i]);\n"
"    int lidx = ro_data_col_or_die(t, label_name);\n"
"    RoData *b = ro_data_box_new(NULL);\n"
"    b->kind = 2;\n"
"    b->nfeat = nfeat;\n"
"    b->feat_cols = xmalloc(sizeof(char *) * (size_t)(nfeat > 0 ? nfeat : 1));\n"
"    for (int i = 0; i < nfeat; i++) b->feat_cols[i] = xstrdup2(t->cols[fidx[i]]);\n"
"    int *counts = NULL;\n"
"    for (int r = 0; r < t->nrows; r++) {\n"
"        const char *label = t->cells[r][lidx];\n"
"        if (!label[0]) continue;\n"
"        double *pt = xmalloc(sizeof(double) * (size_t)(nfeat > 0 ? nfeat : 1));\n"
"        int ok = 1;\n"
"        for (int f = 0; f < nfeat; f++)\n"
"            if (!ro_data_is_num(t->cells[r][fidx[f]], &pt[f])) { ok = 0; break; }\n"
"        if (!ok) { free(pt); continue; }\n"
"        int li = -1;\n"
"        for (int k = 0; k < b->nlabels; k++)\n"
"            if (strcmp(b->labels[k], label) == 0) { li = k; break; }\n"
"        if (li < 0) {\n"
"            if (b->nlabels >= b->labels_cap) {\n"
"                b->labels_cap = b->labels_cap ? b->labels_cap * 2 : 8;\n"
"                b->labels = xrealloc(b->labels, sizeof(char *) * (size_t)b->labels_cap);\n"
"                b->centroids = xrealloc(b->centroids, sizeof(double) * (size_t)b->labels_cap * (size_t)(nfeat > 0 ? nfeat : 1));\n"
"                counts = xrealloc(counts, sizeof(int) * (size_t)b->labels_cap);\n"
"            }\n"
"            li = b->nlabels++;\n"
"            b->labels[li] = xstrdup2(label);\n"
"            counts[li] = 0;\n"
"            for (int f = 0; f < nfeat; f++) b->centroids[li * nfeat + f] = 0;\n"
"        }\n"
"        counts[li]++;\n"
"        for (int f = 0; f < nfeat; f++) b->centroids[li * nfeat + f] += pt[f];\n"
"        free(pt);\n"
"    }\n"
"    free(fidx);\n"
"    if (b->nlabels == 0) {\n"
"        free(counts);\n"
"        ro_data_die(\"state\", \"teach classifier found no usable labeled numeric rows\");\n"
"    }\n"
"    for (int k = 0; k < b->nlabels; k++)\n"
"        for (int f = 0; f < nfeat; f++)\n"
"            b->centroids[k * nfeat + f] /= (double)counts[k];\n"
"    free(counts);\n"
"    return b;\n"
"}\n"
"static char *ro_data_classify(RoData *m, const char *model_name, double *vals, int n) {\n"
"    if (!m || m->kind != 2)\n"
"        ro_data_die(\"type\", \"'classify' needs a classifier model (teach it first with teach classifier ...)\");\n"
"    if (n != m->nfeat)\n"
"        ro_data_fail(\"state\", \"classify: model \\\"%s\\\" expects %d feature values, got %d\", model_name, m->nfeat, n);\n"
"    double best = 0;\n"
"    int bi = 0;\n"
"    for (int k = 0; k < m->nlabels; k++) {\n"
"        double dd = 0;\n"
"        for (int f = 0; f < m->nfeat; f++) {\n"
"            double diff = vals[f] - m->centroids[k * m->nfeat + f];\n"
"            dd += diff * diff;\n"
"        }\n"
"        if (k == 0 || dd < best) { best = dd; bi = k; }\n"
"    }\n"
"    return xstrdup2(m->labels[bi]);\n"
"}\n"
"static RoDataTable *ro_data_kmeans(RoDataTable *src, char **feat_names, int nfeat, int k) {\n"
"    if (k < 1)\n"
"        ro_data_fail(\"state\", \"clusters needs a cluster count of at least 1, got %d\", k);\n"
"    int *fidx = xmalloc(sizeof(int) * (size_t)(nfeat > 0 ? nfeat : 1));\n"
"    for (int i = 0; i < nfeat; i++) fidx[i] = ro_data_col_or_die(src, feat_names[i]);\n"
"    double **pts = xmalloc(sizeof(double *) * (size_t)(src->nrows > 0 ? src->nrows : 1));\n"
"    int *row_pt = xmalloc(sizeof(int) * (size_t)(src->nrows > 0 ? src->nrows : 1));\n"
"    int npts = 0;\n"
"    for (int r = 0; r < src->nrows; r++) {\n"
"        double *pt = xmalloc(sizeof(double) * (size_t)(nfeat > 0 ? nfeat : 1));\n"
"        int ok = 1;\n"
"        for (int f = 0; f < nfeat; f++)\n"
"            if (!ro_data_is_num(src->cells[r][fidx[f]], &pt[f])) { ok = 0; break; }\n"
"        if (!ok) { free(pt); row_pt[r] = -1; continue; }\n"
"        row_pt[r] = npts;\n"
"        pts[npts++] = pt;\n"
"    }\n"
"    free(fidx);\n"
"    if (npts < k)\n"
"        ro_data_fail(\"state\", \"clusters needs at least %d numeric rows, got %d\", k, npts);\n"
"    double **cent = xmalloc(sizeof(double *) * (size_t)k);\n"
"    for (int c = 0; c < k; c++) {\n"
"        cent[c] = xmalloc(sizeof(double) * (size_t)(nfeat > 0 ? nfeat : 1));\n"
"        memcpy(cent[c], pts[c], sizeof(double) * (size_t)nfeat);\n"
"    }\n"
"    int *assign = xmalloc(sizeof(int) * (size_t)npts);\n"
"    for (int i = 0; i < npts; i++) assign[i] = -1;\n"
"    for (int iter = 0; iter < 100; iter++) {\n"
"        int changed = 0;\n"
"        for (int i = 0; i < npts; i++) {\n"
"            double best = 0;\n"
"            int bi = 0;\n"
"            for (int c = 0; c < k; c++) {\n"
"                double dd = 0;\n"
"                for (int f = 0; f < nfeat; f++) {\n"
"                    double diff = pts[i][f] - cent[c][f];\n"
"                    dd += diff * diff;\n"
"                }\n"
"                if (c == 0 || dd < best) { best = dd; bi = c; }\n"
"            }\n"
"            if (assign[i] != bi) { assign[i] = bi; changed = 1; }\n"
"        }\n"
"        double **sums = xmalloc(sizeof(double *) * (size_t)k);\n"
"        int *counts = xmalloc(sizeof(int) * (size_t)k);\n"
"        for (int c = 0; c < k; c++) {\n"
"            sums[c] = xmalloc(sizeof(double) * (size_t)(nfeat > 0 ? nfeat : 1));\n"
"            memset(sums[c], 0, sizeof(double) * (size_t)(nfeat > 0 ? nfeat : 1));\n"
"            counts[c] = 0;\n"
"        }\n"
"        for (int i = 0; i < npts; i++) {\n"
"            counts[assign[i]]++;\n"
"            for (int f = 0; f < nfeat; f++) sums[assign[i]][f] += pts[i][f];\n"
"        }\n"
"        for (int c = 0; c < k; c++)\n"
"            if (counts[c] > 0)\n"
"                for (int f = 0; f < nfeat; f++) cent[c][f] = sums[c][f] / (double)counts[c];\n"
"        for (int c = 0; c < k; c++) free(sums[c]);\n"
"        free(sums);\n"
"        free(counts);\n"
"        if (!changed) break;\n"
"    }\n"
"    RoDataTable *out = ro_data_clone(src);\n"
"    int ccol = ro_data_find_col(out, \"cluster\");\n"
"    if (ccol < 0) {\n"
"        ro_data_add_col(out, \"cluster\");\n"
"        ccol = out->ncols - 1;\n"
"    }\n"
"    for (int r = 0; r < out->nrows; r++) {\n"
"        if (row_pt[r] < 0) {\n"
"            ro_data_set_cell(out, r, ccol, \"\");\n"
"        } else {\n"
"            char buf[40];\n"
"            snprintf(buf, sizeof buf, \"%d\", assign[row_pt[r]]);\n"
"            ro_data_set_cell(out, r, ccol, buf);\n"
"        }\n"
"    }\n"
"    for (int i = 0; i < npts; i++) free(pts[i]);\n"
"    free(pts);\n"
"    free(row_pt);\n"
"    free(assign);\n"
"    for (int c = 0; c < k; c++) free(cent[c]);\n"
"    free(cent);\n"
"    return out;\n"
"}\n"
"static const char *ro_data_ext(const char *path) {\n"
"    const char *slash = strrchr(path, 47);\n"
"    const char *dot = strrchr(path, 46);\n"
"    if (!dot || (slash && dot < slash)) return \"\";\n"
"    return dot + 1;\n"
"}\n"
"static int ro_data_ext_is(const char *path, const char *ext) {\n"
"    const char *e = ro_data_ext(path);\n"
"    while (*e && *ext) {\n"
"        char a = *e++, b = *ext++;\n"
"        if (a >= 65 && a <= 90) a = (char)(a - 65 + 97);\n"
"        if (b >= 65 && b <= 90) b = (char)(b - 65 + 97);\n"
"        if (a != b) return 0;\n"
"    }\n"
"    return *e == 0 && *ext == 0;\n"
"}\n"
"static char *ro_data_base_name(const char *path) {\n"
"    const char *slash = strrchr(path, 47);\n"
"    const char *base = slash ? slash + 1 : path;\n"
"    const char *dot = strrchr(base, 46);\n"
"    if (dot && dot != base) {\n"
"        size_t n = (size_t)(dot - base);\n"
"        char *out = xmalloc(n + 1);\n"
"        memcpy(out, base, n);\n"
"        out[n] = 0;\n"
"        return out;\n"
"    }\n"
"    return xstrdup2(base);\n"
"}\n"
"static char *ro_data_read_all(const char *path) {\n"
"    FILE *f = fopen(path, \"rb\");\n"
"    if (!f)\n"
"        ro_data_fail(\"file\", \"could not read file \\\"%s\\\": %s\", path, strerror(errno));\n"
"    size_t cap = 4096, len = 0;\n"
"    char *buf = xmalloc(cap);\n"
"    for (;;) {\n"
"        if (len + 2048 > cap) { cap *= 2; buf = xrealloc(buf, cap); }\n"
"        size_t n = fread(buf + len, 1, 2048, f);\n"
"        len += n;\n"
"        if (n < 2048) break;\n"
"    }\n"
"    fclose(f);\n"
"    buf[len] = 0;\n"
"    return buf;\n"
"}\n"
"static RoDataTable *ro_data_parse_delim(const char *text, char delim, const char *path) {\n"
"    char ***rows = NULL;\n"
"    int *widths = NULL;\n"
"    int nrows = 0, rows_cap = 0;\n"
"    char **field = NULL;\n"
"    int ncols_cur = 0, field_cap = 0;\n"
"    StrBuf cur = {0};\n"
"    int in_quotes = 0, field_started = 0, line_has_data = 0;\n"
"    const char *p = text;\n"
"    if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;\n"
"    for (;;) {\n"
"        char c = *p;\n"
"        int at_end = (c == 0);\n"
"        int end_row = at_end || c == 10 || (c == 13 && (p[1] == 10 || p[1] == 0));\n"
"        if (!in_quotes && (c == delim || end_row)) {\n"
"            if (c == 13) p++;\n"
"            if (ncols_cur >= field_cap) {\n"
"                field_cap = field_cap ? field_cap * 2 : 8;\n"
"                field = xrealloc(field, sizeof(char *) * (size_t)field_cap);\n"
"            }\n"
"            field[ncols_cur++] = xstrdup2(cur.buf ? cur.buf : \"\");\n"
"            cur.len = 0;\n"
"            if (cur.buf) cur.buf[0] = 0;\n"
"            field_started = 0;\n"
"            if (c == delim) {\n"
"                line_has_data = 1;\n"
"                p++;\n"
"                continue;\n"
"            }\n"
"            if (line_has_data || ncols_cur > 1 || (ncols_cur == 1 && field[0][0] != 0)) {\n"
"                if (nrows >= rows_cap) {\n"
"                    rows_cap = rows_cap ? rows_cap * 2 : 16;\n"
"                    rows = xrealloc(rows, sizeof(char **) * (size_t)rows_cap);\n"
"                    widths = xrealloc(widths, sizeof(int) * (size_t)rows_cap);\n"
"                }\n"
"                char **row = xmalloc(sizeof(char *) * (size_t)(ncols_cur > 0 ? ncols_cur : 1));\n"
"                memcpy(row, field, sizeof(char *) * (size_t)ncols_cur);\n"
"                widths[nrows] = ncols_cur;\n"
"                rows[nrows++] = row;\n"
"            } else {\n"
"                for (int i = 0; i < ncols_cur; i++) free(field[i]);\n"
"            }\n"
"            ncols_cur = 0;\n"
"            line_has_data = 0;\n"
"            if (c == 10) p++;\n"
"            if (at_end) break;\n"
"            continue;\n"
"        }\n"
"        if (at_end) {\n"
"            if (in_quotes)\n"
"                ro_data_fail(\"parse\", \"could not load table from \\\"%s\\\": unterminated quoted field at end of file\", path);\n"
"            break;\n"
"        }\n"
"        line_has_data = 1;\n"
"        if (c == 34) {\n"
"            if (in_quotes && p[1] == 34) { sb_putc(&cur, 34); p += 2; continue; }\n"
"            if (!field_started && cur.len == 0) { in_quotes = !in_quotes; field_started = 1; p++; continue; }\n"
"            if (in_quotes) { in_quotes = 0; p++; continue; }\n"
"            sb_putc(&cur, c); p++; continue;\n"
"        }\n"
"        sb_putc(&cur, c);\n"
"        field_started = 1;\n"
"        p++;\n"
"    }\n"
"    free(cur.buf);\n"
"    free(field);\n"
"    if (nrows == 0)\n"
"        ro_data_fail(\"parse\", \"could not load table from \\\"%s\\\": file is empty\", path);\n"
"    int ncols_hdr = widths[0];\n"
"    for (int c = 0; c < ncols_hdr; c++)\n"
"        for (int dd = 0; dd < c; dd++)\n"
"            if (strcmp(rows[0][c], rows[0][dd]) == 0)\n"
"                ro_data_fail(\"parse\", \"could not load table from \\\"%s\\\": duplicate column name \\\"%s\\\"\", path, rows[0][c]);\n"
"    for (int r = 1; r < nrows; r++)\n"
"        if (widths[r] != ncols_hdr)\n"
"            ro_data_fail(\"parse\", \"could not load table from \\\"%s\\\": row %d has %d fields, expected %d\", path, r + 1, widths[r], ncols_hdr);\n"
"    char *tname = ro_data_base_name(path);\n"
"    RoDataTable *t = ro_data_new_table(tname);\n"
"    free(tname);\n"
"    for (int c = 0; c < ncols_hdr; c++) ro_data_add_col(t, rows[0][c]);\n"
"    for (int r = 1; r < nrows; r++) {\n"
"        char **row = ro_data_new_row(t);\n"
"        for (int c = 0; c < ncols_hdr; c++) {\n"
"            free(row[c]);\n"
"            row[c] = xstrdup2(rows[r][c]);\n"
"        }\n"
"    }\n"
"    for (int r = 0; r < nrows; r++) {\n"
"        for (int c = 0; c < widths[r]; c++) free(rows[r][c]);\n"
"        free(rows[r]);\n"
"    }\n"
"    free(rows);\n"
"    free(widths);\n"
"    return t;\n"
"}\n"
"static char *ro_data_json_cell(RoJson *j) {\n"
"    if (!j) return xstrdup2(\"\");\n"
"    switch (j->kind) {\n"
"        case 0: return xstrdup2(\"\");\n"
"        case 1: return xstrdup2(j->b ? \"true\" : \"false\");\n"
"        case 2: {\n"
"            char buf[40];\n"
"            snprintf(buf, sizeof buf, \"%lld\", (long long)j->i);\n"
"            return xstrdup2(buf);\n"
"        }\n"
"        case 3: return ro_data_fmt_num(j->f);\n"
"        case 4: return xstrdup2(j->s ? j->s : \"\");\n"
"        default: {\n"
"            char *s = ro_json_serialize(j, 0);\n"
"            char *out = xstrdup2(s ? s : \"\");\n"
"            free(s);\n"
"            return out;\n"
"        }\n"
"    }\n"
"}\n"
"static RoDataTable *ro_data_table_from_json(RoJson **objs, int nobjs, const char *path) {\n"
"    for (int i = 0; i < nobjs; i++)\n"
"        if (!objs[i] || objs[i]->kind != 6)\n"
"            ro_data_fail(\"parse\", \"could not load table from \\\"%s\\\": JSON rows must be objects\", path);\n"
"    char *tname = ro_data_base_name(path);\n"
"    RoDataTable *t = ro_data_new_table(tname);\n"
"    free(tname);\n"
"    for (int i = 0; i < nobjs; i++)\n"
"        for (int k = 0; k < objs[i]->count; k++)\n"
"            if (ro_data_find_col(t, objs[i]->keys[k]) < 0)\n"
"                ro_data_add_col(t, objs[i]->keys[k]);\n"
"    for (int i = 0; i < nobjs; i++) {\n"
"        char **row = ro_data_new_row(t);\n"
"        for (int c = 0; c < t->ncols; c++) {\n"
"            RoJson *v = NULL;\n"
"            for (int k = 0; k < objs[i]->count; k++)\n"
"                if (strcmp(objs[i]->keys[k], t->cols[c]) == 0) { v = objs[i]->items[k]; break; }\n"
"            char *txt = ro_data_json_cell(v);\n"
"            free(row[c]);\n"
"            row[c] = txt;\n"
"        }\n"
"    }\n"
"    return t;\n"
"}\n"
"static RoDataTable *ro_data_load_json_text(const char *text, const char *path) {\n"
"    const char *p = text;\n"
"    while (*p == 32 || *p == 9 || *p == 10 || *p == 13) p++;\n"
"    if (*p == 91) {\n"
"        RoJson *root = ro_json_parse(text);\n"
"        if (!root || root->kind != 5) {\n"
"            if (root) ro_json_release(root);\n"
"            ro_data_fail(\"parse\", \"could not load table from \\\"%s\\\": expected a JSON array of objects\", path);\n"
"        }\n"
"        RoDataTable *t = ro_data_table_from_json(root->items, (int)root->count, path);\n"
"        ro_json_release(root);\n"
"        return t;\n"
"    }\n"
"    if (*p == 123) {\n"
"        RoJson **objs = NULL;\n"
"        int n = 0, cap = 0;\n"
"        const char *line = text;\n"
"        while (*line) {\n"
"            const char *nl = strchr(line, 10);\n"
"            size_t len = nl ? (size_t)(nl - line) : strlen(line);\n"
"            while (len > 0 && (line[len - 1] == 13 || line[len - 1] == 32 || line[len - 1] == 9)) len--;\n"
"            size_t off = 0;\n"
"            while (off < len && (line[off] == 32 || line[off] == 9)) off++;\n"
"            if (off < len) {\n"
"                char *segment = xmalloc(len - off + 1);\n"
"                memcpy(segment, line + off, len - off);\n"
"                segment[len - off] = 0;\n"
"                RoJson *j = ro_json_parse(segment);\n"
"                free(segment);\n"
"                if (n >= cap) {\n"
"                    cap = cap ? cap * 2 : 8;\n"
"                    objs = xrealloc(objs, sizeof(RoJson *) * (size_t)cap);\n"
"                }\n"
"                objs[n++] = j;\n"
"            }\n"
"            if (!nl) break;\n"
"            line = nl + 1;\n"
"        }\n"
"        if (n == 0)\n"
"            ro_data_fail(\"parse\", \"could not load table from \\\"%s\\\": file is empty\", path);\n"
"        RoDataTable *t = ro_data_table_from_json(objs, n, path);\n"
"        for (int i = 0; i < n; i++) ro_json_release(objs[i]);\n"
"        free(objs);\n"
"        return t;\n"
"    }\n"
"    ro_data_fail(\"parse\", \"could not load table from \\\"%s\\\": expected a JSON array of objects\", path);\n"
"    return NULL;\n"
"}\n"
"static RoData *ro_data_load_file(const char *path, int fmt) {\n"
"    char *text = ro_data_read_all(path);\n"
"    RoDataTable *t = NULL;\n"
"    if (fmt == 0) t = ro_data_parse_delim(text, 44, path);\n"
"    else if (fmt == 1) t = ro_data_parse_delim(text, 9, path);\n"
"    else if (fmt == 2) t = ro_data_load_json_text(text, path);\n"
"    else {\n"
"        if (ro_data_ext_is(path, \"csv\")) t = ro_data_parse_delim(text, 44, path);\n"
"        else if (ro_data_ext_is(path, \"tsv\")) t = ro_data_parse_delim(text, 9, path);\n"
"        else if (ro_data_ext_is(path, \"json\") || ro_data_ext_is(path, \"jsonl\")) t = ro_data_load_json_text(text, path);\n"
"        else {\n"
"            const char *nl = strchr(text, 10);\n"
"            size_t first_len = nl ? (size_t)(nl - text) : strlen(text);\n"
"            int has_tab = 0;\n"
"            for (size_t i = 0; i < first_len; i++)\n"
"                if (text[i] == 9) { has_tab = 1; break; }\n"
"            t = ro_data_parse_delim(text, has_tab ? 9 : 44, path);\n"
"        }\n"
"    }\n"
"    free(text);\n"
"    return ro_data_box_new(t);\n"
"}\n"
"static void ro_data_json_escape_into(StrBuf *sb, const char *s) {\n"
"    sb_putc(sb, 34);\n"
"    for (const unsigned char *p = (const unsigned char *)(s ? s : \"\"); *p; p++) {\n"
"        switch (*p) {\n"
"            case 34: sb_puts(sb, \"\\\\\\\"\"); break;\n"
"            case 92: sb_puts(sb, \"\\\\\\\\\"); break;\n"
"            case 10: sb_puts(sb, \"\\\\n\"); break;\n"
"            case 13: sb_puts(sb, \"\\\\r\"); break;\n"
"            case 9: sb_puts(sb, \"\\\\t\"); break;\n"
"            default:\n"
"                if (*p < 0x20) {\n"
"                    char ub[8];\n"
"                    snprintf(ub, sizeof ub, \"\\\\u%04x\", *p);\n"
"                    sb_puts(sb, ub);\n"
"                } else sb_putc(sb, (char)*p);\n"
"        }\n"
"    }\n"
"    sb_putc(sb, 34);\n"
"}\n"
"static void ro_data_write_csv_field(StrBuf *sb, const char *text, char delim) {\n"
"    const char *s = text ? text : \"\";\n"
"    int need = strchr(s, delim) || strchr(s, 34) || strchr(s, 10) || strchr(s, 13);\n"
"    if (!need) { sb_puts(sb, s); return; }\n"
"    sb_putc(sb, 34);\n"
"    for (const char *p = s; *p; p++) {\n"
"        if (*p == 34) sb_puts(sb, \"\\\"\\\"\");\n"
"        else sb_putc(sb, *p);\n"
"    }\n"
"    sb_putc(sb, 34);\n"
"}\n"
"static void ro_data_save_table(const RoDataTable *t, const char *path) {\n"
"    StrBuf sb = {0};\n"
"    if (ro_data_ext_is(path, \"csv\") || ro_data_ext_is(path, \"tsv\")) {\n"
"        char delim = ro_data_ext_is(path, \"tsv\") ? 9 : 44;\n"
"        for (int c = 0; c < t->ncols; c++) {\n"
"            if (c) sb_putc(&sb, delim);\n"
"            ro_data_write_csv_field(&sb, t->cols[c], delim);\n"
"        }\n"
"        sb_putc(&sb, 10);\n"
"        for (int r = 0; r < t->nrows; r++) {\n"
"            for (int c = 0; c < t->ncols; c++) {\n"
"                if (c) sb_putc(&sb, delim);\n"
"                ro_data_write_csv_field(&sb, t->cells[r][c], delim);\n"
"            }\n"
"            sb_putc(&sb, 10);\n"
"        }\n"
"    } else if (ro_data_ext_is(path, \"json\")) {\n"
"        if (t->nrows == 0) {\n"
"            sb_puts(&sb, \"[]\\n\");\n"
"        } else {\n"
"            sb_puts(&sb, \"[\\n\");\n"
"            for (int r = 0; r < t->nrows; r++) {\n"
"                sb_puts(&sb, \"  {\");\n"
"                for (int c = 0; c < t->ncols; c++) {\n"
"                    if (c) sb_puts(&sb, \", \");\n"
"                    ro_data_json_escape_into(&sb, t->cols[c]);\n"
"                    sb_puts(&sb, \": \");\n"
"                    double v;\n"
"                    if (ro_data_is_num(t->cells[r][c], &v)) {\n"
"                        char *nt = ro_data_fmt_num(v);\n"
"                        sb_puts(&sb, nt);\n"
"                        free(nt);\n"
"                    } else {\n"
"                        ro_data_json_escape_into(&sb, t->cells[r][c]);\n"
"                    }\n"
"                }\n"
"                sb_puts(&sb, \"}\");\n"
"                if (r + 1 < t->nrows) sb_putc(&sb, 44);\n"
"                sb_putc(&sb, 10);\n"
"            }\n"
"            sb_puts(&sb, \"]\\n\");\n"
"        }\n"
"    } else {\n"
"        ro_data_fail(\"state\", \"could not save table to \\\"%s\\\": unknown extension (use .csv, .tsv or .json)\", path);\n"
"    }\n"
"    FILE *f = fopen(path, \"wb\");\n"
"    if (!f)\n"
"        ro_data_fail(\"file\", \"could not write file \\\"%s\\\": %s\", path, strerror(errno));\n"
"    if (sb.buf) fwrite(sb.buf, 1, sb.len, f);\n"
"    if (fclose(f) != 0)\n"
"        ro_data_fail(\"file\", \"could not write file \\\"%s\\\": %s\", path, strerror(errno));\n"
"    free(sb.buf);\n"
"}\n"
"static void ro_data_show_table(const RoDataTable *t) {\n"
"    if (t->ncols == 0) {\n"
"        printf(\"(empty table)\\n\");\n"
"        return;\n"
"    }\n"
"    int shown = t->nrows < 10 ? t->nrows : 10;\n"
"    int *widths = xmalloc(sizeof(int) * (size_t)t->ncols);\n"
"    for (int c = 0; c < t->ncols; c++) widths[c] = (int)strlen(t->cols[c]);\n"
"    for (int r = 0; r < shown; r++)\n"
"        for (int c = 0; c < t->ncols; c++) {\n"
"            int w = (int)strlen(t->cells[r][c]);\n"
"            if (w > widths[c]) widths[c] = w;\n"
"        }\n"
"    for (int pass = 0; pass < 2; pass++) {\n"
"        int rows_here = pass == 0 ? 1 : shown;\n"
"        for (int r = 0; r < rows_here; r++) {\n"
"            StrBuf sb = {0};\n"
"            for (int c = 0; c < t->ncols; c++) {\n"
"                if (c) sb_puts(&sb, \"  \");\n"
"                const char *cell = pass == 0 ? t->cols[c] : t->cells[r][c];\n"
"                sb_puts(&sb, cell);\n"
"                for (int k = (int)strlen(cell); k < widths[c]; k++) sb_putc(&sb, 32);\n"
"            }\n"
"            while (sb.len > 0 && sb.buf[sb.len - 1] == 32) sb.buf[--sb.len] = 0;\n"
"            printf(\"%s\\n\", sb.buf ? sb.buf : \"\");\n"
"            free(sb.buf);\n"
"        }\n"
"    }\n"
"    free(widths);\n"
"    if (t->nrows > shown)\n"
"        printf(\"... %lld more rows\\n\", (long long)(t->nrows - shown));\n"
"}\n"
"static RoData *ro_data_make_table(const char *name, char **cols, int ncols) {\n"
"    RoDataTable *t = ro_data_new_table(name);\n"
"    for (int i = 0; i < ncols; i++) {\n"
"        if (ro_data_find_col(t, cols[i]) >= 0)\n"
"            ro_data_fail(\"state\", \"duplicate column name \\\"%s\\\" in make table\", cols[i]);\n"
"        ro_data_add_col(t, cols[i]);\n"
"    }\n"
"    return ro_data_box_new(t);\n"
"}\n"
"static void ro_data_add_row(RoData *d, const char *varname, char **cells, int n) {\n"
"    RoDataTable *t = d->tab;\n"
"    if (n != t->ncols)\n"
"        ro_data_fail(\"state\", \"add row to \\\"%s\\\": expected %d values, got %d\", varname, t->ncols, n);\n"
"    char **row = ro_data_new_row(t);\n"
"    for (int c = 0; c < t->ncols; c++) {\n"
"        free(row[c]);\n"
"        row[c] = xstrdup2(cells[c] ? cells[c] : \"\");\n"
"    }\n"
"}\n"
"static void ro_data_add_column_values(RoData *d, const char *varname, const char *colname, char **cells, int n) {\n"
"    RoDataTable *t = d->tab;\n"
"    if (n != t->nrows)\n"
"        ro_data_fail(\"state\", \"add column \\\"%s\\\" to \\\"%s\\\": expected %d values, got %d\", colname, varname, t->nrows, n);\n"
"    if (ro_data_find_col(t, colname) >= 0)\n"
"        ro_data_fail(\"state\", \"column \\\"%s\\\" already exists in table \\\"%s\\\" (use change column to replace it)\", colname, varname);\n"
"    ro_data_add_col(t, colname);\n"
"    int c = t->ncols - 1;\n"
"    for (int r = 0; r < t->nrows; r++)\n"
"        ro_data_set_cell(t, r, c, cells[r] ? cells[r] : \"\");\n"
"}\n"
"static void ro_data_rename_col(RoData *d, const char *varname, const char *oldname, const char *newname) {\n"
"    RoDataTable *t = d->tab;\n"
"    int c = ro_data_col_or_die(t, oldname);\n"
"    if (ro_data_find_col(t, newname) >= 0)\n"
"        ro_data_fail(\"state\", \"column \\\"%s\\\" already exists in table \\\"%s\\\"\", newname, varname);\n"
"    free(t->cols[c]);\n"
"    t->cols[c] = xstrdup2(newname);\n"
"}\n"
"static void ro_data_drop_col(RoData *d, const char *colname) {\n"
"    RoDataTable *t = d->tab;\n"
"    int c = ro_data_col_or_die(t, colname);\n"
"    free(t->cols[c]);\n"
"    for (int i = c + 1; i < t->ncols; i++) t->cols[i - 1] = t->cols[i];\n"
"    t->ncols--;\n"
"    for (int r = 0; r < t->nrows; r++) {\n"
"        free(t->cells[r][c]);\n"
"        for (int i = c + 1; i < t->ncols + 1; i++) t->cells[r][i - 1] = t->cells[r][i];\n"
"    }\n"
"}\n"
"static RoDataTable *ro_data_header_clone(const RoDataTable *src) {\n"
"    RoDataTable *out = ro_data_new_table(src->name);\n"
"    for (int c = 0; c < src->ncols; c++) ro_data_add_col(out, src->cols[c]);\n"
"    return out;\n"
"}\n"
"static void ro_data_append_row_copy(RoDataTable *out, const RoDataTable *src, int r) {\n"
"    char **row = ro_data_new_row(out);\n"
"    for (int c = 0; c < src->ncols; c++) {\n"
"        free(row[c]);\n"
"        row[c] = xstrdup2(src->cells[r][c]);\n"
"    }\n"
"}\n"
"static RoDataTable *ro_data_pick(const RoDataTable *src, char **cols, int ncols) {\n"
"    RoDataTable *out = ro_data_new_table(\"\");\n"
"    int *idx = xmalloc(sizeof(int) * (size_t)(ncols > 0 ? ncols : 1));\n"
"    for (int i = 0; i < ncols; i++) {\n"
"        idx[i] = ro_data_col_or_die(src, cols[i]);\n"
"        ro_data_add_col(out, src->cols[idx[i]]);\n"
"    }\n"
"    for (int r = 0; r < src->nrows; r++) {\n"
"        char **row = ro_data_new_row(out);\n"
"        for (int i = 0; i < ncols; i++) {\n"
"            free(row[i]);\n"
"            row[i] = xstrdup2(src->cells[r][idx[i]]);\n"
"        }\n"
"    }\n"
"    free(idx);\n"
"    return out;\n"
"}\n"
"static RoDataTable *ro_data_first(const RoDataTable *src, int want) {\n"
"    RoDataTable *out = ro_data_new_table(src->name);\n"
"    for (int c = 0; c < src->ncols; c++) ro_data_add_col(out, src->cols[c]);\n"
"    int take = want < src->nrows ? want : src->nrows;\n"
"    for (int r = 0; r < take; r++) ro_data_append_row_copy(out, src, r);\n"
"    return out;\n"
"}\n"
"static char **ro_data_columns_list(RoData *d, int64_t *out_n) {\n"
"    RoDataTable *t = d->tab;\n"
"    char **out = xmalloc(sizeof(char *) * (size_t)(t->ncols > 0 ? t->ncols : 1));\n"
"    for (int c = 0; c < t->ncols; c++) out[c] = xstrdup2(t->cols[c]);\n"
"    *out_n = t->ncols;\n"
"    return out;\n"
"}\n"
"static char **ro_data_column_strings(RoData *d, const char *colname, int64_t *out_n) {\n"
"    RoDataTable *t = d->tab;\n"
"    int c = ro_data_col_or_die(t, colname);\n"
"    char **out = xmalloc(sizeof(char *) * (size_t)(t->nrows > 0 ? t->nrows : 1));\n"
"    for (int r = 0; r < t->nrows; r++) out[r] = xstrdup2(t->cells[r][c]);\n"
"    *out_n = t->nrows;\n"
"    return out;\n"
"}\n"
"static double *ro_data_numbers(RoData *d, const char *colname, int64_t *out_n) {\n"
"    RoDataTable *t = d->tab;\n"
"    int c = ro_data_col_or_die(t, colname);\n"
"    double *out = xmalloc(sizeof(double) * (size_t)(t->nrows > 0 ? t->nrows : 1));\n"
"    double v;\n"
"    for (int r = 0; r < t->nrows; r++) {\n"
"        if (!ro_data_is_num(t->cells[r][c], &v))\n"
"            ro_data_fail(\"state\", \"column \\\"%s\\\" is not numeric (row %d has \\\"%s\\\")\", colname, r, t->cells[r][c]);\n"
"        out[r] = v;\n"
"    }\n"
"    *out_n = t->nrows;\n"
"    return out;\n"
"}\n"
"static char *ro_data_value_at(RoData *d, const char *varname, int64_t row, const char *colname) {\n"
"    RoDataTable *t = d->tab;\n"
"    int c = ro_data_col_or_die(t, colname);\n"
"    if (row < 0 || row >= t->nrows)\n"
"        ro_data_fail(\"range\", \"row %lld out of range (table \\\"%s\\\" has %d rows)\", (long long)row, varname, t->nrows);\n"
"    return xstrdup2(t->cells[row][c]);\n"
"}\n"
"static _Bool ro_data_has_col(const RoDataTable *t, const char *name) {\n"
"    return ro_data_find_col(t, name) >= 0;\n"
"}\n"
"static double ro_data_row_num(const RoDataTable *t, int row, const char *name) {\n"
"    int c = ro_data_find_col(t, name);\n"
"    double v = 0;\n"
"    if (c >= 0) ro_data_is_num(t->cells[row][c], &v);\n"
"    return v;\n"
"}\n"
"static char *ro_data_row_text(const RoDataTable *t, int row, const char *name) {\n"
"    int c = ro_data_find_col(t, name);\n"
"    if (c < 0) return ro_str_box(\"\");\n"
"    return ro_str_box(t->cells[row][c]);\n"
"}\n"
"static char *ro_data_concat(const char *a, const char *b) {\n"
"    const char *x = a ? a : \"\", *y = b ? b : \"\";\n"
"    char *joined = xmalloc(strlen(x) + strlen(y) + 1);\n"
"    strcpy(joined, x);\n"
"    strcat(joined, y);\n"
"    char *boxed = ro_str_box(joined);\n"
"    free(joined);\n"
"    return boxed;\n"
"}\n"
"static _Bool ro_data_str_contains(const char *s, const char *needle) {\n"
"    return strstr(s ? s : \"\", needle ? needle : \"\") != NULL;\n"
"}\n"
"static _Bool ro_data_str_starts(const char *s, const char *pre) {\n"
"    const char *x = s ? s : \"\", *y = pre ? pre : \"\";\n"
"    return strncmp(x, y, strlen(y)) == 0;\n"
"}\n"
"static _Bool ro_data_str_ends(const char *s, const char *suf) {\n"
"    const char *x = s ? s : \"\", *y = suf ? suf : \"\";\n"
"    size_t lx = strlen(x), ly = strlen(y);\n"
"    return lx >= ly && strcmp(x + lx - ly, y) == 0;\n"
"}\n"
"static int64_t ro_data_str_len(const char *s) {\n"
"    int64_t n = 0;\n"
"    for (const unsigned char *p = (const unsigned char *)(s ? s : \"\"); *p; p++)\n"
"        if ((*p & 0xC0) != 0x80) n++;\n"
"    return n;\n"
"}\n"
"static int ro_data_name_cmp(const void *a, const void *b) {\n"
"    return strcmp(*(char *const *)a, *(char *const *)b);\n"
"}\n"
"static char **ro_data_files(const char *folder, int64_t *out_n) {\n"
"    DIR *dir = opendir(folder);\n"
"    if (!dir)\n"
"        ro_data_fail(\"file\", \"could not list folder \\\"%s\\\": %s\", folder, strerror(errno));\n"
"    char **names = NULL;\n"
"    int n = 0, cap = 0;\n"
"    struct dirent *de;\n"
"    while ((de = readdir(dir)) != NULL) {\n"
"        if (strcmp(de->d_name, \".\") == 0 || strcmp(de->d_name, \"..\") == 0) continue;\n"
"        char full[1024];\n"
"        snprintf(full, sizeof full, \"%s/%s\", folder, de->d_name);\n"
"        struct stat st;\n"
"        if (stat(full, &st) != 0 || !S_ISREG(st.st_mode)) continue;\n"
"        if (n >= cap) { cap = cap ? cap * 2 : 16; names = xrealloc(names, sizeof(char *) * (size_t)cap); }\n"
"        names[n++] = xstrdup2(de->d_name);\n"
"    }\n"
"    closedir(dir);\n"
"    qsort(names, (size_t)n, sizeof(char *), ro_data_name_cmp);\n"
"    *out_n = n;\n"
"    return names;\n"
"}\n"
"static const char *RO_DATA_PALETTE[10] = {\n"
"    \"#1f77b4\", \"#ff7f0e\", \"#2ca02c\", \"#d62728\", \"#9467bd\",\n"
"    \"#8c564b\", \"#e377c2\", \"#7f7f7f\", \"#bcbd22\", \"#17becf\"\n"
"};\n"
"static void ro_data_xml_escape_into(StrBuf *sb, const char *text) {\n"
"    for (const char *p = text ? text : \"\"; *p; p++) {\n"
"        switch (*p) {\n"
"            case 38: sb_puts(sb, \"&amp;\"); break;\n"
"            case 60: sb_puts(sb, \"&lt;\"); break;\n"
"            case 62: sb_puts(sb, \"&gt;\"); break;\n"
"            case 34: sb_puts(sb, \"&quot;\"); break;\n"
"            case 39: sb_puts(sb, \"&#39;\"); break;\n"
"            default: sb_putc(sb, *p);\n"
"        }\n"
"    }\n"
"}\n"
"static void ro_data_write_text_file(const char *path, const char *buf, size_t len) {\n"
"    FILE *f = fopen(path, \"wb\");\n"
"    if (!f)\n"
"        ro_data_fail(\"file\", \"could not write file \\\"%s\\\": %s\", path, strerror(errno));\n"
"    if (len) fwrite(buf, 1, len, f);\n"
"    if (fclose(f) != 0)\n"
"        ro_data_fail(\"file\", \"could not write file \\\"%s\\\": %s\", path, strerror(errno));\n"
"}\n"
"typedef struct { double x, y; } RoDataPoint;\n"
"static int ro_data_point_cmp(const void *a, const void *b) {\n"
"    double x = ((const RoDataPoint *)a)->x, y = ((const RoDataPoint *)b)->x;\n"
"    return (x > y) - (x < y);\n"
"}\n"
"static void ro_data_agg_pairs(const RoDataTable *t, int label_col, int value_col,\n"
"                              char ***out_labels, double **out_vals, int *out_n) {\n"
"    char **labels = NULL;\n"
"    double *vals = NULL;\n"
"    int n = 0, cap = 0;\n"
"    double v;\n"
"    for (int r = 0; r < t->nrows; r++) {\n"
"        if (!ro_data_is_num(t->cells[r][value_col], &v)) continue;\n"
"        const char *label = t->cells[r][label_col];\n"
"        int idx = -1;\n"
"        for (int i = 0; i < n; i++)\n"
"            if (strcmp(labels[i], label) == 0) { idx = i; break; }\n"
"        if (idx < 0) {\n"
"            if (n >= cap) {\n"
"                cap = cap ? cap * 2 : 8;\n"
"                labels = xrealloc(labels, sizeof(char *) * (size_t)cap);\n"
"                vals = xrealloc(vals, sizeof(double) * (size_t)cap);\n"
"            }\n"
"            idx = n++;\n"
"            labels[idx] = xstrdup2(label);\n"
"            vals[idx] = 0;\n"
"        }\n"
"        vals[idx] += v;\n"
"    }\n"
"    *out_labels = labels;\n"
"    *out_vals = vals;\n"
"    *out_n = n;\n"
"}\n"
"static void ro_data_svg_ticks(StrBuf *sb, double ymin, double ymax, int y0, int plot_h, int left, int right) {\n"
"    for (int i = 0; i <= 4; i++) {\n"
"        double v = ymin + (ymax - ymin) * (double)i / 4.0;\n"
"        int y = y0 - (int)((v - ymin) / (ymax - ymin) * (double)plot_h + 0.5);\n"
"        if (i == 0) y = y0;\n"
"        char buf[512];\n"
"        snprintf(buf, sizeof buf, \"<line x1=\\\"%d\\\" y1=\\\"%d\\\" x2=\\\"%d\\\" y2=\\\"%d\\\" stroke=\\\"#dddddd\\\"/>\\n\", left, y, right, y);\n"
"        sb_puts(sb, buf);\n"
"        char *lab = ro_data_fmt_axis(v);\n"
"        snprintf(buf, sizeof buf, \"<text x=\\\"%d\\\" y=\\\"%d\\\" text-anchor=\\\"end\\\" font-size=\\\"11\\\" fill=\\\"#333333\\\">%s</text>\\n\", left - 6, y + 4, lab);\n"
"        free(lab);\n"
"        sb_puts(sb, buf);\n"
"    }\n"
"}\n"
"static void ro_data_svg_axes(StrBuf *sb, int left, int y0, int right) {\n"
"    char buf[256];\n"
"    snprintf(buf, sizeof buf, \"<line x1=\\\"%d\\\" y1=\\\"%d\\\" x2=\\\"%d\\\" y2=\\\"%d\\\" stroke=\\\"#333333\\\"/>\\n\", left, y0, right, y0);\n"
"    sb_puts(sb, buf);\n"
"    snprintf(buf, sizeof buf, \"<line x1=\\\"%d\\\" y1=\\\"%d\\\" x2=\\\"%d\\\" y2=\\\"%d\\\" stroke=\\\"#333333\\\"/>\\n\", left, y0, left, y0 - 360);\n"
"    sb_puts(sb, buf);\n"
"}\n"
"static void ro_data_svg_tip_open(StrBuf *sb, int interactive, const char *tip) {\n"
"    if (!interactive || !tip) return;\n"
"    sb_puts(sb, \" class=\\\"tip\\\" data-tip=\\\"\");\n"
"    ro_data_xml_escape_into(sb, tip);\n"
"    sb_putc(sb, 34);\n"
"}\n"
"static StrBuf ro_data_chart_svg(const RoDataTable *t, int kind, const char *col, const char *col2,\n"
"                                char **cols, int ncols, int bins, const char *title,\n"
"                                int interactive, const char *path) {\n"
"    StrBuf sb = {0};\n"
"    const int W = 720, H = 460, L = 70, R = 20, T = 44, B = 56;\n"
"    const int pw = W - L - R, ph = H - T - B, y0 = T + ph, right = L + pw;\n"
"    char def_title[256];\n"
"    const char *plot_title = title;\n"
"    if (!plot_title || !plot_title[0]) {\n"
"        switch (kind) {\n"
"            case RD_CHART_BAR: case RD_CHART_PIE:\n"
"                snprintf(def_title, sizeof def_title, \"%s by %s\", col2 ? col2 : \"\", col ? col : \"\");\n"
"                break;\n"
"            case RD_CHART_LINE: case RD_CHART_SCATTER:\n"
"                snprintf(def_title, sizeof def_title, \"%s vs %s\", col2 ? col2 : \"\", col ? col : \"\");\n"
"                break;\n"
"            case RD_CHART_HIST:\n"
"                snprintf(def_title, sizeof def_title, \"Distribution of %s\", col ? col : \"\");\n"
"                break;\n"
"            case RD_CHART_BOX:\n"
"                snprintf(def_title, sizeof def_title, \"%s by %s\", col ? col : \"\", col2 ? col2 : \"\");\n"
"                break;\n"
"            case RD_CHART_HEAT:\n"
"                snprintf(def_title, sizeof def_title, \"Correlation\");\n"
"                break;\n"
"            default:\n"
"                snprintf(def_title, sizeof def_title, \"Chart\");\n"
"                break;\n"
"        }\n"
"        plot_title = def_title;\n"
"    }\n"
"    sb_puts(&sb, \"<svg xmlns=\\\"http://www.w3.org/2000/svg\\\" width=\\\"720\\\" height=\\\"460\\\" viewBox=\\\"0 0 720 460\\\" font-family=\\\"sans-serif\\\">\\n\");\n"
"    sb_puts(&sb, \"<rect x=\\\"0\\\" y=\\\"0\\\" width=\\\"720\\\" height=\\\"460\\\" fill=\\\"#ffffff\\\"/>\\n\");\n"
"    sb_puts(&sb, \"<text x=\\\"360\\\" y=\\\"26\\\" text-anchor=\\\"middle\\\" font-size=\\\"16\\\" fill=\\\"#111111\\\">\");\n"
"    ro_data_xml_escape_into(&sb, plot_title);\n"
"    sb_puts(&sb, \"</text>\\n\");\n"
"    if (kind == RD_CHART_BAR || kind == RD_CHART_PIE) {\n"
"        int lc = ro_data_col_or_die(t, col);\n"
"        int vc = ro_data_col_or_die(t, col2);\n"
"        char **labels = NULL;\n"
"        double *vals = NULL;\n"
"        int n = 0;\n"
"        ro_data_agg_pairs(t, lc, vc, &labels, &vals, &n);\n"
"        if (n == 0)\n"
"            ro_data_fail(\"state\", \"chart has no numeric values in column \\\"%s\\\"\", col2);\n"
"        if (kind == RD_CHART_BAR) {\n"
"            double ymax = 0;\n"
"            for (int i = 0; i < n; i++) if (vals[i] > ymax) ymax = vals[i];\n"
"            if (ymax == 0) ymax = 1;\n"
"            ro_data_svg_ticks(&sb, 0, ymax, y0, ph, L, right);\n"
"            ro_data_svg_axes(&sb, L, y0, right);\n"
"            double slot = (double)pw / (double)n;\n"
"            for (int i = 0; i < n; i++) {\n"
"                double bw = slot * 0.7;\n"
"                int x = L + (int)(slot * i + (slot - bw) / 2.0 + 0.5);\n"
"                double bh = (vals[i] / ymax) * (double)ph;\n"
"                int y = y0 - (int)(bh + 0.5);\n"
"                int hh = y0 - y;\n"
"                if (vals[i] < 0) { y = y0; hh = (int)((-vals[i] / ymax) * (double)ph + 0.5); }\n"
"                char *vs = ro_data_fmt_num(vals[i]);\n"
"                char tip[512];\n"
"                snprintf(tip, sizeof tip, \"%s: %s\", labels[i], vs);\n"
"                free(vs);\n"
"                char buf[256];\n"
"                snprintf(buf, sizeof buf, \"<rect x=\\\"%d\\\" y=\\\"%d\\\" width=\\\"%d\\\" height=\\\"%d\\\" fill=\\\"%s\\\"\", x, y, (int)(bw + 0.5), hh, RO_DATA_PALETTE[i % 10]);\n"
"                sb_puts(&sb, buf);\n"
"                ro_data_svg_tip_open(&sb, interactive, tip);\n"
"                sb_puts(&sb, \"/>\\n\");\n"
"                const char *lab = labels[i];\n"
"                if (n > 8) {\n"
"                    double cxp = (double)x + bw / 2.0;\n"
"                    snprintf(buf, sizeof buf, \"<text x=\\\"%.1f\\\" y=\\\"%d\\\" text-anchor=\\\"end\\\" font-size=\\\"11\\\" fill=\\\"#333333\\\" transform=\\\"rotate(-30 %.1f %d)\\\">\", cxp, y0 + 16, cxp, y0 + 16);\n"
"                } else {\n"
"                    snprintf(buf, sizeof buf, \"<text x=\\\"%d\\\" y=\\\"%d\\\" text-anchor=\\\"middle\\\" font-size=\\\"11\\\" fill=\\\"#333333\\\">\", x + (int)(bw / 2.0 + 0.5), y0 + 16);\n"
"                }\n"
"                sb_puts(&sb, buf);\n"
"                ro_data_xml_escape_into(&sb, lab);\n"
"                sb_puts(&sb, \"</text>\\n\");\n"
"            }\n"
"        } else {\n"
"            double total = 0;\n"
"            for (int i = 0; i < n; i++) if (vals[i] > 0) total += vals[i];\n"
"            if (total <= 0)\n"
"                ro_data_fail(\"state\", \"pie chart needs positive values in column \\\"%s\\\"\", col2);\n"
"            int cx = L + 180, cy = T + ph / 2, rad = ph / 2 - 10;\n"
"            if (rad > 150) rad = 150;\n"
"            double acc = 0;\n"
"            int drawn = 0;\n"
"            for (int i = 0; i < n; i++) {\n"
"                if (vals[i] <= 0) continue;\n"
"                double a0 = acc / total * 6.283185307179586;\n"
"                acc += vals[i];\n"
"                double a1 = acc / total * 6.283185307179586;\n"
"                char *vs = ro_data_fmt_num(vals[i]);\n"
"                char tip[512];\n"
"                snprintf(tip, sizeof tip, \"%s: %s\", labels[i], vs);\n"
"                char buf[768];\n"
"                if (drawn > 0 && a1 - a0 >= 6.283185307179586 - 1e-9) {\n"
"                    snprintf(buf, sizeof buf, \"<circle cx=\\\"%d\\\" cy=\\\"%d\\\" r=\\\"%d\\\" fill=\\\"%s\\\"\", cx, cy, rad, RO_DATA_PALETTE[i % 10]);\n"
"                } else {\n"
"                    double x1 = cx + rad * cos(a0 - 1.5707963267948966), y1 = cy + rad * sin(a0 - 1.5707963267948966);\n"
"                    double x2 = cx + rad * cos(a1 - 1.5707963267948966), y2 = cy + rad * sin(a1 - 1.5707963267948966);\n"
"                    int large = (a1 - a0) > 3.141592653589793 ? 1 : 0;\n"
"                    snprintf(buf, sizeof buf, \"<path d=\\\"M %d %d L %.1f %.1f A %d %d 0 %d 1 %.1f %.1f Z\\\" fill=\\\"%s\\\"\", cx, cy, x1, y1, rad, rad, large, x2, y2, RO_DATA_PALETTE[i % 10]);\n"
"                }\n"
"                sb_puts(&sb, buf);\n"
"                ro_data_svg_tip_open(&sb, interactive, tip);\n"
"                sb_puts(&sb, \"/>\\n\");\n"
"                free(vs);\n"
"                drawn++;\n"
"            }\n"
"            int ly = cy - (drawn * 20) / 2;\n"
"            for (int i = 0; i < n; i++) {\n"
"                if (vals[i] <= 0) continue;\n"
"                char *vs = ro_data_fmt_num(vals[i]);\n"
"                char buf[256];\n"
"                snprintf(buf, sizeof buf, \"<rect x=\\\"%d\\\" y=\\\"%d\\\" width=\\\"12\\\" height=\\\"12\\\" fill=\\\"%s\\\"/>\", cx + rad + 24, ly, RO_DATA_PALETTE[i % 10]);\n"
"                sb_puts(&sb, buf);\n"
"                snprintf(buf, sizeof buf, \"<text x=\\\"%d\\\" y=\\\"%d\\\" font-size=\\\"12\\\" fill=\\\"#111111\\\">\", cx + rad + 42, ly + 11);\n"
"                sb_puts(&sb, buf);\n"
"                ro_data_xml_escape_into(&sb, labels[i]);\n"
"                sb_puts(&sb, \": \");\n"
"                sb_puts(&sb, vs);\n"
"                sb_puts(&sb, \"</text>\\n\");\n"
"                free(vs);\n"
"                ly += 20;\n"
"            }\n"
"        }\n"
"        for (int i = 0; i < n; i++) free(labels[i]);\n"
"        free(labels);\n"
"        free(vals);\n"
"    } else if (kind == RD_CHART_LINE || kind == RD_CHART_SCATTER) {\n"
"        int xc = ro_data_col_or_die(t, col);\n"
"        int yc = ro_data_col_or_die(t, col2);\n"
"        RoDataPoint *pts = xmalloc(sizeof(RoDataPoint) * (size_t)(t->nrows > 0 ? t->nrows : 1));\n"
"        int n = 0;\n"
"        for (int r = 0; r < t->nrows; r++) {\n"
"            double x, y;\n"
"            if (!ro_data_is_num(t->cells[r][xc], &x) || !ro_data_is_num(t->cells[r][yc], &y)) continue;\n"
"            pts[n].x = x;\n"
"            pts[n].y = y;\n"
"            n++;\n"
"        }\n"
"        if (n == 0)\n"
"            ro_data_fail(\"state\", \"chart has no numeric values in columns \\\"%s\\\" and \\\"%s\\\"\", col, col2);\n"
"        if (kind == RD_CHART_LINE) qsort(pts, (size_t)n, sizeof(RoDataPoint), ro_data_point_cmp);\n"
"        double xmin = pts[0].x, xmax = pts[0].x, ymin = pts[0].y, ymax = pts[0].y;\n"
"        for (int i = 0; i < n; i++) {\n"
"            if (pts[i].x < xmin) xmin = pts[i].x;\n"
"            if (pts[i].x > xmax) xmax = pts[i].x;\n"
"            if (pts[i].y < ymin) ymin = pts[i].y;\n"
"            if (pts[i].y > ymax) ymax = pts[i].y;\n"
"        }\n"
"        if (xmax == xmin) { xmax += 0.5; xmin -= 0.5; }\n"
"        if (ymax == ymin) { ymax += 0.5; ymin -= 0.5; }\n"
"        double xpad = (xmax - xmin) * 0.05, ypad = (ymax - ymin) * 0.05;\n"
"        xmin -= xpad; xmax += xpad; ymin -= ypad; ymax += ypad;\n"
"        ro_data_svg_ticks(&sb, ymin, ymax, y0, ph, L, right);\n"
"        ro_data_svg_axes(&sb, L, y0, right);\n"
"        if (kind == RD_CHART_LINE) {\n"
"            sb_puts(&sb, \"<polyline points=\\\"\");\n"
"            for (int i = 0; i < n; i++) {\n"
"                int px = L + (int)((pts[i].x - xmin) / (xmax - xmin) * (double)pw + 0.5);\n"
"                int py = y0 - (int)((pts[i].y - ymin) / (ymax - ymin) * (double)ph + 0.5);\n"
"                char buf[64];\n"
"                snprintf(buf, sizeof buf, \"%s%d,%d\", i ? \" \" : \"\", px, py);\n"
"                sb_puts(&sb, buf);\n"
"            }\n"
"            sb_puts(&sb, \"\\\" fill=\\\"none\\\" stroke=\\\"#1f77b4\\\" stroke-width=\\\"2\\\"/>\\n\");\n"
"        }\n"
"        for (int i = 0; i < n; i++) {\n"
"            int px = L + (int)((pts[i].x - xmin) / (xmax - xmin) * (double)pw + 0.5);\n"
"            int py = y0 - (int)((pts[i].y - ymin) / (ymax - ymin) * (double)ph + 0.5);\n"
"            char *xs = ro_data_fmt_num(pts[i].x), *ys = ro_data_fmt_num(pts[i].y);\n"
"            char tip[256];\n"
"            snprintf(tip, sizeof tip, \"(%s, %s)\", xs, ys);\n"
"            free(xs); free(ys);\n"
"            char buf[256];\n"
"            snprintf(buf, sizeof buf, \"<circle cx=\\\"%d\\\" cy=\\\"%d\\\" r=\\\"%d\\\" fill=\\\"#1f77b4\\\"\", px, py, kind == RD_CHART_LINE ? 3 : 4);\n"
"            sb_puts(&sb, buf);\n"
"            ro_data_svg_tip_open(&sb, interactive, tip);\n"
"            sb_puts(&sb, \"/>\\n\");\n"
"        }\n"
"        char *xlo = ro_data_fmt_axis(xmin), *xhi = ro_data_fmt_axis(xmax);\n"
"        char buf[512];\n"
"        snprintf(buf, sizeof buf, \"<text x=\\\"%d\\\" y=\\\"%d\\\" font-size=\\\"11\\\" fill=\\\"#333333\\\">%s</text>\\n\", L, y0 + 16, xlo);\n"
"        sb_puts(&sb, buf);\n"
"        snprintf(buf, sizeof buf, \"<text x=\\\"%d\\\" y=\\\"%d\\\" text-anchor=\\\"end\\\" font-size=\\\"11\\\" fill=\\\"#333333\\\">%s</text>\\n\", right, y0 + 16, xhi);\n"
"        sb_puts(&sb, buf);\n"
"        free(xlo); free(xhi);\n"
"        free(pts);\n"
"    } else if (kind == RD_CHART_HIST) {\n"
"        int vc = ro_data_col_or_die(t, col);\n"
"        int n = 0;\n"
"        double *vals = ro_data_collect_nums(t, vc, &n);\n"
"        if (n == 0) {\n"
"            free(vals);\n"
"            ro_data_fail(\"state\", \"histogram of \\\"%s\\\" has no numeric values\", col);\n"
"        }\n"
"        int nb = bins > 0 ? bins : 10;\n"
"        double mn = vals[0], mx = vals[0];\n"
"        for (int i = 0; i < n; i++) {\n"
"            if (vals[i] < mn) mn = vals[i];\n"
"            if (vals[i] > mx) mx = vals[i];\n"
"        }\n"
"        if (mx == mn) mx = mn + 1;\n"
"        double width = (mx - mn) / (double)nb;\n"
"        int *counts = xmalloc(sizeof(int) * (size_t)nb);\n"
"        memset(counts, 0, sizeof(int) * (size_t)nb);\n"
"        for (int i = 0; i < n; i++) {\n"
"            int bi = (int)((vals[i] - mn) / width);\n"
"            if (bi >= nb) bi = nb - 1;\n"
"            if (bi < 0) bi = 0;\n"
"            counts[bi]++;\n"
"        }\n"
"        int cmax = 0;\n"
"        for (int i = 0; i < nb; i++) if (counts[i] > cmax) cmax = counts[i];\n"
"        if (cmax == 0) cmax = 1;\n"
"        ro_data_svg_ticks(&sb, 0, cmax, y0, ph, L, right);\n"
"        ro_data_svg_axes(&sb, L, y0, right);\n"
"        double slot = (double)pw / (double)nb;\n"
"        for (int i = 0; i < nb; i++) {\n"
"            int x = L + (int)(slot * i + 0.5);\n"
"            int bw = (int)(slot * 0.9 + 0.5);\n"
"            int hh = (int)((double)counts[i] / (double)cmax * (double)ph + 0.5);\n"
"            char *los = ro_data_fmt_axis(mn + width * i), *his = ro_data_fmt_axis(mn + width * (i + 1));\n"
"            char tip[256];\n"
"            snprintf(tip, sizeof tip, \"%s-%s: %d\", los, his, counts[i]);\n"
"            free(los); free(his);\n"
"            char buf[256];\n"
"            snprintf(buf, sizeof buf, \"<rect x=\\\"%d\\\" y=\\\"%d\\\" width=\\\"%d\\\" height=\\\"%d\\\" fill=\\\"#1f77b4\\\"\", x, y0 - hh, bw, hh);\n"
"            sb_puts(&sb, buf);\n"
"            ro_data_svg_tip_open(&sb, interactive, tip);\n"
"            sb_puts(&sb, \"/>\\n\");\n"
"        }\n"
"        free(counts);\n"
"        free(vals);\n"
"    } else if (kind == RD_CHART_BOX) {\n"
"        int vc = ro_data_col_or_die(t, col);\n"
"        int gc = ro_data_col_or_die(t, col2);\n"
"        char **labels = NULL;\n"
"        int n = 0, cap = 0;\n"
"        double gmin = 0, gmax = 0;\n"
"        int have = 0;\n"
"        for (int r = 0; r < t->nrows; r++) {\n"
"            const char *lab = t->cells[r][gc];\n"
"            int found = 0;\n"
"            for (int i = 0; i < n; i++)\n"
"                if (strcmp(labels[i], lab) == 0) { found = 1; break; }\n"
"            if (!found) {\n"
"                if (n >= cap) {\n"
"                    cap = cap ? cap * 2 : 8;\n"
"                    labels = xrealloc(labels, sizeof(char *) * (size_t)cap);\n"
"                }\n"
"                labels[n++] = xstrdup2(lab);\n"
"            }\n"
"            double v;\n"
"            if (ro_data_is_num(t->cells[r][vc], &v)) {\n"
"                if (!have) { gmin = gmax = v; have = 1; }\n"
"                else {\n"
"                    if (v < gmin) gmin = v;\n"
"                    if (v > gmax) gmax = v;\n"
"                }\n"
"            }\n"
"        }\n"
"        if (!have)\n"
"            ro_data_fail(\"state\", \"box chart of \\\"%s\\\" has no numeric values\", col);\n"
"        if (gmax == gmin) { gmax += 0.5; gmin -= 0.5; }\n"
"        double pad = (gmax - gmin) * 0.05;\n"
"        gmin -= pad; gmax += pad;\n"
"        ro_data_svg_ticks(&sb, gmin, gmax, y0, ph, L, right);\n"
"        ro_data_svg_axes(&sb, L, y0, right);\n"
"        double slot = (double)pw / (double)(n > 0 ? n : 1);\n"
"        for (int gi = 0; gi < n; gi++) {\n"
"            double *vals = xmalloc(sizeof(double) * (size_t)(t->nrows > 0 ? t->nrows : 1));\n"
"            int nv = 0;\n"
"            double v;\n"
"            for (int r = 0; r < t->nrows; r++)\n"
"                if (strcmp(t->cells[r][gc], labels[gi]) == 0 && ro_data_is_num(t->cells[r][vc], &v))\n"
"                    vals[nv++] = v;\n"
"            if (nv == 0) { free(vals); continue; }\n"
"            qsort(vals, (size_t)nv, sizeof(double), ro_data_cmp_double);\n"
"            double q1 = ro_data_quantile_of(vals, nv, 0.25);\n"
"            double med = ro_data_quantile_of(vals, nv, 0.5);\n"
"            double q3 = ro_data_quantile_of(vals, nv, 0.75);\n"
"            double iqr = q3 - q1;\n"
"            double flo = q1 - 1.5 * iqr, fhi = q3 + 1.5 * iqr;\n"
"            double wlo = vals[nv - 1], whi = vals[0];\n"
"            for (int i = 0; i < nv; i++) {\n"
"                if (vals[i] >= flo) { wlo = vals[i]; break; }\n"
"            }\n"
"            for (int i = nv - 1; i >= 0; i--) {\n"
"                if (vals[i] <= fhi) { whi = vals[i]; break; }\n"
"            }\n"
"            double bw = slot * 0.5;\n"
"            int cxp = L + (int)(slot * gi + slot / 2.0 + 0.5);\n"
"            int x = cxp - (int)(bw / 2.0 + 0.5);\n"
"            int yq1 = y0 - (int)((q1 - gmin) / (gmax - gmin) * (double)ph + 0.5);\n"
"            int yq3 = y0 - (int)((q3 - gmin) / (gmax - gmin) * (double)ph + 0.5);\n"
"            int ymed = y0 - (int)((med - gmin) / (gmax - gmin) * (double)ph + 0.5);\n"
"            int ywlo = y0 - (int)((wlo - gmin) / (gmax - gmin) * (double)ph + 0.5);\n"
"            int ywhi = y0 - (int)((whi - gmin) / (gmax - gmin) * (double)ph + 0.5);\n"
"            char buf[512];\n"
"            char *meds = ro_data_fmt_num(med);\n"
"            char tip[512];\n"
"            snprintf(tip, sizeof tip, \"%s: median %s\", labels[gi], meds);\n"
"            free(meds);\n"
"            snprintf(buf, sizeof buf, \"<line x1=\\\"%d\\\" y1=\\\"%d\\\" x2=\\\"%d\\\" y2=\\\"%d\\\" stroke=\\\"#333333\\\"/>\\n\", cxp, ywhi, cxp, yq3);\n"
"            sb_puts(&sb, buf);\n"
"            snprintf(buf, sizeof buf, \"<line x1=\\\"%d\\\" y1=\\\"%d\\\" x2=\\\"%d\\\" y2=\\\"%d\\\" stroke=\\\"#333333\\\"/>\\n\", cxp, yq1, cxp, ywlo);\n"
"            sb_puts(&sb, buf);\n"
"            snprintf(buf, sizeof buf, \"<rect x=\\\"%d\\\" y=\\\"%d\\\" width=\\\"%d\\\" height=\\\"%d\\\" fill=\\\"#cfe3f5\\\" stroke=\\\"#333333\\\"\", x, yq3, (int)(bw + 0.5), yq1 - yq3);\n"
"            sb_puts(&sb, buf);\n"
"            ro_data_svg_tip_open(&sb, interactive, tip);\n"
"            sb_puts(&sb, \"/>\\n\");\n"
"            snprintf(buf, sizeof buf, \"<line x1=\\\"%d\\\" y1=\\\"%d\\\" x2=\\\"%d\\\" y2=\\\"%d\\\" stroke=\\\"#d62728\\\" stroke-width=\\\"2\\\"/>\\n\", x, ymed, x + (int)(bw + 0.5), ymed);\n"
"            sb_puts(&sb, buf);\n"
"            for (int i = 0; i < nv; i++) {\n"
"                if (vals[i] >= flo && vals[i] <= fhi) continue;\n"
"                int py = y0 - (int)((vals[i] - gmin) / (gmax - gmin) * (double)ph + 0.5);\n"
"                snprintf(buf, sizeof buf, \"<circle cx=\\\"%d\\\" cy=\\\"%d\\\" r=\\\"3\\\" fill=\\\"#333333\\\"/>\\n\", cxp, py);\n"
"                sb_puts(&sb, buf);\n"
"            }\n"
"            snprintf(buf, sizeof buf, \"<text x=\\\"%d\\\" y=\\\"%d\\\" text-anchor=\\\"middle\\\" font-size=\\\"11\\\" fill=\\\"#333333\\\">\", cxp, y0 + 16);\n"
"            sb_puts(&sb, buf);\n"
"            ro_data_xml_escape_into(&sb, labels[gi]);\n"
"            sb_puts(&sb, \"</text>\\n\");\n"
"            free(vals);\n"
"        }\n"
"        for (int i = 0; i < n; i++) free(labels[i]);\n"
"        free(labels);\n"
"    } else if (kind == RD_CHART_HEAT) {\n"
"        int *idx = xmalloc(sizeof(int) * (size_t)(ncols > 0 ? ncols : 1));\n"
"        for (int i = 0; i < ncols; i++) idx[i] = ro_data_col_or_die(t, cols[i]);\n"
"        double cell = (double)(pw - 130) / (double)(ncols > 0 ? ncols : 1);\n"
"        double cellh = (double)(ph - 30) / (double)(ncols > 0 ? ncols : 1);\n"
"        if (cellh < cell) cell = cellh;\n"
"        if (cell < 8) cell = 8;\n"
"        int gx = L + 110, gy = T + 10;\n"
"        for (int i = 0; i < ncols; i++) {\n"
"            char buf[256];\n"
"            snprintf(buf, sizeof buf, \"<text x=\\\"%d\\\" y=\\\"%d\\\" text-anchor=\\\"end\\\" font-size=\\\"11\\\" fill=\\\"#333333\\\">\", gx - 6, gy + (int)(cell * i + cell / 2.0 + 4));\n"
"            sb_puts(&sb, buf);\n"
"            ro_data_xml_escape_into(&sb, cols[i]);\n"
"            sb_puts(&sb, \"</text>\\n\");\n"
"            snprintf(buf, sizeof buf, \"<text x=\\\"%.1f\\\" y=\\\"%d\\\" text-anchor=\\\"end\\\" font-size=\\\"11\\\" fill=\\\"#333333\\\" transform=\\\"rotate(-30 %.1f %d)\\\">\", gx + cell * i + cell / 2.0, gy - 6, gx + cell * i + cell / 2.0, gy - 6);\n"
"            sb_puts(&sb, buf);\n"
"            ro_data_xml_escape_into(&sb, cols[i]);\n"
"            sb_puts(&sb, \"</text>\\n\");\n"
"        }\n"
"        for (int i = 0; i < ncols; i++) {\n"
"            for (int j = 0; j < ncols; j++) {\n"
"                double r;\n"
"                if (i == j) r = 1.0;\n"
"                else {\n"
"                    double sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;\n"
"                    int nn = 0;\n"
"                    for (int rr = 0; rr < t->nrows; rr++) {\n"
"                        double x, y;\n"
"                        if (!ro_data_is_num(t->cells[rr][idx[i]], &x) || !ro_data_is_num(t->cells[rr][idx[j]], &y)) continue;\n"
"                        sx += x; sy += y; sxx += x * x; syy += y * y; sxy += x * y;\n"
"                        nn++;\n"
"                    }\n"
"                    if (nn < 2) r = 0;\n"
"                    else {\n"
"                        double mx = sx / nn, my = sy / nn;\n"
"                        double vx = sxx / nn - mx * mx, vy = syy / nn - my * my;\n"
"                        r = (vx <= 0 || vy <= 0) ? 0 : (sxy / nn - mx * my) / sqrt(vx * vy);\n"
"                    }\n"
"                }\n"
"                int cr, cg, cb;\n"
"                if (r < 0) {\n"
"                    double f = r + 1.0;\n"
"                    cr = (int)(33 + (247 - 33) * f + 0.5);\n"
"                    cg = (int)(102 + (247 - 102) * f + 0.5);\n"
"                    cb = (int)(172 + (247 - 172) * f + 0.5);\n"
"                } else {\n"
"                    cr = (int)(247 + (178 - 247) * r + 0.5);\n"
"                    cg = (int)(247 + (24 - 247) * r + 0.5);\n"
"                    cb = (int)(247 + (43 - 247) * r + 0.5);\n"
"                }\n"
"                int x = gx + (int)(cell * j + 0.5);\n"
"                int y = gy + (int)(cell * i + 0.5);\n"
"                int wdt = (int)(cell + 0.5) - 1;\n"
"                char buf[512];\n"
"                snprintf(buf, sizeof buf, \"<rect x=\\\"%d\\\" y=\\\"%d\\\" width=\\\"%d\\\" height=\\\"%d\\\" fill=\\\"#%02x%02x%02x\\\"\", x, y, wdt, wdt, cr, cg, cb);\n"
"                sb_puts(&sb, buf);\n"
"                char tip[512];\n"
"                snprintf(tip, sizeof tip, \"%s vs %s: %.2f\", cols[i], cols[j], r > 1 ? 1 : r < -1 ? -1 : r);\n"
"                ro_data_svg_tip_open(&sb, interactive, tip);\n"
"                sb_puts(&sb, \"/>\\n\");\n"
"                char *vs = ro_data_fmt_axis(r);\n"
"                snprintf(buf, sizeof buf, \"<text x=\\\"%d\\\" y=\\\"%d\\\" text-anchor=\\\"middle\\\" font-size=\\\"11\\\" fill=\\\"#111111\\\">%.2f</text>\\n\", x + wdt / 2, y + wdt / 2 + 4, r > 1 ? 1.0 : r < -1 ? -1.0 : r);\n"
"                free(vs);\n"
"                sb_puts(&sb, buf);\n"
"            }\n"
"        }\n"
"        free(idx);\n"
"    } else {\n"
"        ro_data_fail(\"state\", \"unknown chart kind %d for \\\"%s\\\"\", kind, path);\n"
"    }\n"
"    sb_puts(&sb, \"</svg>\\n\");\n"
"    return sb;\n"
"}\n"
"static const char *RO_DATA_TIP_CSS =\n"
"    \"#tip{position:fixed;pointer-events:none;background:#111111;color:#ffffff;padding:4px 8px;border-radius:4px;font-size:12px;display:none;z-index:10}\\n\";\n"
"static const char *RO_DATA_TIP_JS =\n"
"    \"<script>const tip=document.getElementById('tip');\"\n"
"    \"document.querySelectorAll('.tip').forEach(el=>{\"\n"
"    \"el.addEventListener('mouseenter',e=>{tip.textContent=el.getAttribute('data-tip');tip.style.display='block';});\"\n"
"    \"el.addEventListener('mousemove',e=>{tip.style.left=(e.clientX+12)+'px';tip.style.top=(e.clientY+12)+'px';});\"\n"
"    \"el.addEventListener('mouseleave',()=>{tip.style.display='none';});});</script>\\n\";\n"
"static void ro_data_write_chart(RoDataTable *t, int kind, const char *col, const char *col2,\n"
"                                char **cols, int ncols, int bins, const char *title, const char *path) {\n"
"    int interactive;\n"
"    if (ro_data_ext_is(path, \"svg\")) interactive = 0;\n"
"    else if (ro_data_ext_is(path, \"html\") || ro_data_ext_is(path, \"htm\")) interactive = 1;\n"
"    else ro_data_fail(\"state\", \"could not write chart to \\\"%s\\\": use a .svg or .html file path\", path);\n"
"    StrBuf svg = ro_data_chart_svg(t, kind, col, col2, cols, ncols, bins, title, interactive, path);\n"
"    if (!interactive) {\n"
"        ro_data_write_text_file(path, svg.buf ? svg.buf : \"\", svg.len);\n"
"        free(svg.buf);\n"
"        return;\n"
"    }\n"
"    const char *ptitle = title && title[0] ? title : \"Chart\";\n"
"    StrBuf html = {0};\n"
"    sb_puts(&html, \"<!DOCTYPE html>\\n<html lang=\\\"en\\\">\\n<head>\\n<meta charset=\\\"utf-8\\\">\\n<title>\");\n"
"    ro_data_xml_escape_into(&html, ptitle);\n"
"    sb_puts(&html, \"</title>\\n<style>body{font-family:sans-serif;margin:24px;color:#111111}svg{max-width:100%;height:auto}\");\n"
"    sb_puts(&html, RO_DATA_TIP_CSS);\n"
"    sb_puts(&html, \"</style>\\n</head>\\n<body>\\n\");\n"
"    if (svg.buf) sb_puts(&html, svg.buf);\n"
"    sb_puts(&html, \"<div id=\\\"tip\\\"></div>\\n\");\n"
"    sb_puts(&html, RO_DATA_TIP_JS);\n"
"    sb_puts(&html, \"</body>\\n</html>\\n\");\n"
"    ro_data_write_text_file(path, html.buf ? html.buf : \"\", html.len);\n"
"    free(svg.buf);\n"
"    free(html.buf);\n"
"}\n"
"static void ro_data_dashboard(RoDataTable *t, const char *title, const char *path) {\n"
"    if (!ro_data_ext_is(path, \"html\") && !ro_data_ext_is(path, \"htm\"))\n"
"        ro_data_fail(\"state\", \"could not write dashboard to \\\"%s\\\": use an .html file path\", path);\n"
"    const char *ptitle = title && title[0] ? title : (t->name && t->name[0] ? t->name : \"Data dashboard\");\n"
"    StrBuf sb = {0};\n"
"    sb_puts(&sb, \"<!DOCTYPE html>\\n<html lang=\\\"en\\\">\\n<head>\\n<meta charset=\\\"utf-8\\\">\\n<title>\");\n"
"    ro_data_xml_escape_into(&sb, ptitle);\n"
"    sb_puts(&sb, \"</title>\\n<style>\"\n"
"                 \"body{font-family:sans-serif;margin:24px;color:#111111;background:#fafafa}\"\n"
"                 \"h1{font-size:26px}h2{font-size:19px;margin-top:32px}\"\n"
"                 \".cards{display:flex;gap:12px;flex-wrap:wrap}\"\n"
"                 \".card{background:#ffffff;border:1px solid #dddddd;border-radius:8px;padding:12px 16px;min-width:140px}\"\n"
"                 \".card .k{font-size:12px;color:#666666;text-transform:uppercase}\"\n"
"                 \".card .v{font-size:22px;font-weight:bold}\"\n"
"                 \"table{border-collapse:collapse;background:#ffffff}\"\n"
"                 \"th,td{border:1px solid #dddddd;padding:5px 9px;font-size:13px}\"\n"
"                 \"th{background:#f0f0f0}td.num{text-align:right}\"\n"
"                 \".scroll{overflow:auto;max-height:420px;border:1px solid #dddddd}\"\n"
"                 \"svg{max-width:100%;height:auto;background:#ffffff;border:1px solid #dddddd;border-radius:8px}\");\n"
"    sb_puts(&sb, RO_DATA_TIP_CSS);\n"
"    sb_puts(&sb, \"</style>\\n</head>\\n<body>\\n<h1>\");\n"
"    ro_data_xml_escape_into(&sb, ptitle);\n"
"    sb_puts(&sb, \"</h1>\\n<div class=\\\"cards\\\">\\n\");\n"
"    char buf[256];\n"
"    int nnumeric = 0, first_num = -1, second_num = -1, first_text = -1;\n"
"    for (int c = 0; c < t->ncols; c++) {\n"
"        if (ro_data_col_is_numeric(t, c)) {\n"
"            nnumeric++;\n"
"            if (first_num < 0) first_num = c;\n"
"            else if (second_num < 0) second_num = c;\n"
"        } else if (first_text < 0) first_text = c;\n"
"    }\n"
"    snprintf(buf, sizeof buf, \"<div class=\\\"card\\\"><div class=\\\"k\\\">Rows</div><div class=\\\"v\\\">%d</div></div>\\n\", t->nrows);\n"
"    sb_puts(&sb, buf);\n"
"    snprintf(buf, sizeof buf, \"<div class=\\\"card\\\"><div class=\\\"k\\\">Columns</div><div class=\\\"v\\\">%d</div></div>\\n\", t->ncols);\n"
"    sb_puts(&sb, buf);\n"
"    snprintf(buf, sizeof buf, \"<div class=\\\"card\\\"><div class=\\\"k\\\">Numeric columns</div><div class=\\\"v\\\">%d</div></div>\\n\", nnumeric);\n"
"    sb_puts(&sb, buf);\n"
"    if (first_num >= 0) {\n"
"        int n = 0;\n"
"        double *vals = ro_data_collect_nums(t, first_num, &n);\n"
"        double tot = ro_data_agg_value(vals, n, RD_AGG_TOTAL);\n"
"        double avg = ro_data_agg_value(vals, n, RD_AGG_AVERAGE);\n"
"        char *ts = ro_data_fmt_num(tot), *as = ro_data_fmt_num(avg);\n"
"        snprintf(buf, sizeof buf, \"<div class=\\\"card\\\"><div class=\\\"k\\\">%s total</div><div class=\\\"v\\\">%s</div></div>\\n\", t->cols[first_num], ts);\n"
"        sb_puts(&sb, buf);\n"
"        snprintf(buf, sizeof buf, \"<div class=\\\"card\\\"><div class=\\\"k\\\">%s average</div><div class=\\\"v\\\">%s</div></div>\\n\", t->cols[first_num], as);\n"
"        sb_puts(&sb, buf);\n"
"        free(ts); free(as);\n"
"        free(vals);\n"
"    }\n"
"    sb_puts(&sb, \"</div>\\n<h2>Data</h2>\\n<div class=\\\"scroll\\\"><table>\\n<thead><tr>\");\n"
"    for (int c = 0; c < t->ncols; c++) {\n"
"        sb_puts(&sb, \"<th>\");\n"
"        ro_data_xml_escape_into(&sb, t->cols[c]);\n"
"        sb_puts(&sb, \"</th>\");\n"
"    }\n"
"    sb_puts(&sb, \"</tr></thead>\\n<tbody>\\n\");\n"
"    int show_rows = t->nrows < 200 ? t->nrows : 200;\n"
"    for (int r = 0; r < show_rows; r++) {\n"
"        sb_puts(&sb, \"<tr>\");\n"
"        for (int c = 0; c < t->ncols; c++) {\n"
"            double v;\n"
"            sb_puts(&sb, ro_data_is_num(t->cells[r][c], &v) ? \"<td class=\\\"num\\\">\" : \"<td>\");\n"
"            ro_data_xml_escape_into(&sb, t->cells[r][c]);\n"
"            sb_puts(&sb, \"</td>\");\n"
"        }\n"
"        sb_puts(&sb, \"</tr>\\n\");\n"
"    }\n"
"    sb_puts(&sb, \"</tbody></table></div>\\n\");\n"
"    if (t->nrows > show_rows) {\n"
"        snprintf(buf, sizeof buf, \"<p>... %lld more rows not shown</p>\\n\", (long long)(t->nrows - show_rows));\n"
"        sb_puts(&sb, buf);\n"
"    }\n"
"    if (first_text >= 0 && first_num >= 0) {\n"
"        sb_puts(&sb, \"<h2>\");\n"
"        ro_data_xml_escape_into(&sb, t->cols[first_num]);\n"
"        sb_puts(&sb, \" by \");\n"
"        ro_data_xml_escape_into(&sb, t->cols[first_text]);\n"
"        sb_puts(&sb, \"</h2>\\n\");\n"
"        StrBuf svg = ro_data_chart_svg(t, RD_CHART_BAR, t->cols[first_text], t->cols[first_num], NULL, 0, 0, NULL, 1, path);\n"
"        if (svg.buf) sb_puts(&sb, svg.buf);\n"
"        free(svg.buf);\n"
"    }\n"
"    if (first_num >= 0 && second_num >= 0) {\n"
"        sb_puts(&sb, \"<h2>\");\n"
"        ro_data_xml_escape_into(&sb, t->cols[first_num]);\n"
"        sb_puts(&sb, \" vs \");\n"
"        ro_data_xml_escape_into(&sb, t->cols[second_num]);\n"
"        sb_puts(&sb, \"</h2>\\n\");\n"
"        StrBuf svg = ro_data_chart_svg(t, RD_CHART_SCATTER, t->cols[second_num], t->cols[first_num], NULL, 0, 0, NULL, 1, path);\n"
"        if (svg.buf) sb_puts(&sb, svg.buf);\n"
"        free(svg.buf);\n"
"        sb_puts(&sb, \"<h2>Correlation</h2>\\n\");\n"
"        char *numcols[8];\n"
"        int nn2 = 0;\n"
"        for (int c = 0; c < t->ncols && nn2 < 8; c++)\n"
"            if (ro_data_col_is_numeric(t, c)) numcols[nn2++] = t->cols[c];\n"
"        StrBuf heat = ro_data_chart_svg(t, RD_CHART_HEAT, NULL, NULL, numcols, nn2, 0, NULL, 1, path);\n"
"        if (heat.buf) sb_puts(&sb, heat.buf);\n"
"        free(heat.buf);\n"
"    }\n"
"    sb_puts(&sb, \"<div id=\\\"tip\\\"></div>\\n\");\n"
"    sb_puts(&sb, RO_DATA_TIP_JS);\n"
"    sb_puts(&sb, \"</body>\\n</html>\\n\");\n"
"    ro_data_write_text_file(path, sb.buf ? sb.buf : \"\", sb.len);\n"
"    free(sb.buf);\n"
"}\n"
"\n";
static const char EM_FILESYS_PRELUDE[] =
"/* Filesys (filesys import). Messages and exit codes mirror the\n"
" * interpreter implementation in rolang.c exactly. */\n"
"#include <dirent.h>\n"
"static FILE *ro_fs_cur;\n"
"static char *ro_fs_path;\n"
"static _Noreturn void ro_fs_die(const char *kind, const char *msg) {\n"
"    int code = strcmp(kind, \"file\") == 0 ? 2 : 10;\n"
"    fprintf(stderr, \"error[%s]: %s\\n\", kind, msg);\n"
"    exit(code);\n"
"}\n"
"static void ro_fs_open_for(const char *path, const char *mode, const char *verb) {\n"
"    if (ro_fs_cur) { fclose(ro_fs_cur); ro_fs_cur = NULL; }\n"
"    free(ro_fs_path);\n"
"    ro_fs_path = xstrdup2(path ? path : \"\");\n"
"    ro_fs_cur = fopen(path, mode);\n"
"    if (!ro_fs_cur) {\n"
"        char buf[640];\n"
"        snprintf(buf, sizeof buf, \"could not %s file \\\"%s\\\": %s\", verb, path, strerror(errno));\n"
"        ro_fs_die(\"file\", buf);\n"
"    }\n"
"}\n"
"static void ro_fs_write(const char *txt, int newline) {\n"
"    if (!ro_fs_cur)\n"
"        ro_fs_die(\"state\", \"no file is open (use create_file or open_file first)\");\n"
"    fputs(txt ? txt : \"\", ro_fs_cur);\n"
"    if (newline) fputc('\\n', ro_fs_cur);\n"
"    fflush(ro_fs_cur);\n"
"}\n"
"static void ro_fs_close(void) {\n"
"    if (ro_fs_cur) { fclose(ro_fs_cur); ro_fs_cur = NULL; }\n"
"    free(ro_fs_path);\n"
"    ro_fs_path = NULL;\n"
"}\n"
"static char *ro_fs_read_all(const char *path) {\n"
"    FILE *f = fopen(path, \"rb\");\n"
"    if (!f) {\n"
"        char buf[640];\n"
"        snprintf(buf, sizeof buf, \"could not read file \\\"%s\\\": %s\", path, strerror(errno));\n"
"        ro_fs_die(\"file\", buf);\n"
"    }\n"
"    size_t cap = 4096, len = 0;\n"
"    char *buf = xmalloc(cap);\n"
"    for (;;) {\n"
"        if (len + 2048 > cap) { cap *= 2; buf = xrealloc(buf, cap); }\n"
"        size_t n = fread(buf + len, 1, 2048, f);\n"
"        len += n;\n"
"        if (n < 2048) break;\n"
"    }\n"
"    fclose(f);\n"
"    buf[len] = 0;\n"
"    return ro_str_box_take(buf);\n"
"}\n"
"static int ro_fs_name_cmp(const void *a, const void *b) {\n"
"    return strcmp(*(char *const *)a, *(char *const *)b);\n"
"}\n"
"static char **ro_fs_list(const char *path, int64_t *out_n) {\n"
"    DIR *d = opendir(path);\n"
"    if (!d) {\n"
"        char buf[640];\n"
"        snprintf(buf, sizeof buf, \"could not list folder \\\"%s\\\": %s\", path, strerror(errno));\n"
"        ro_fs_die(\"file\", buf);\n"
"    }\n"
"    char **names = NULL;\n"
"    int64_t n = 0, cap = 0;\n"
"    struct dirent *de;\n"
"    while ((de = readdir(d)) != NULL) {\n"
"        if (strcmp(de->d_name, \".\") == 0 || strcmp(de->d_name, \"..\") == 0) continue;\n"
"        if (n >= cap) { cap = cap ? cap * 2 : 16; names = xrealloc(names, (size_t)cap * sizeof(char *)); }\n"
"        names[n++] = xstrdup2(de->d_name);\n"
"    }\n"
"    closedir(d);\n"
"    qsort(names, (size_t)n, sizeof(char *), ro_fs_name_cmp);\n"
"    *out_n = n;\n"
"    return names;\n"
"}\n"
"static void ro_fs_copy(const char *src, const char *dst) {\n"
"    FILE *in = fopen(src, \"rb\");\n"
"    if (!in) {\n"
"        char buf[768];\n"
"        snprintf(buf, sizeof buf, \"could not copy file \\\"%s\\\" to \\\"%s\\\": %s\", src, dst, strerror(errno));\n"
"        ro_fs_die(\"file\", buf);\n"
"    }\n"
"    FILE *out = fopen(dst, \"wb\");\n"
"    if (!out) {\n"
"        char buf[768];\n"
"        snprintf(buf, sizeof buf, \"could not copy file \\\"%s\\\" to \\\"%s\\\": %s\", src, dst, strerror(errno));\n"
"        fclose(in);\n"
"        ro_fs_die(\"file\", buf);\n"
"    }\n"
"    char buf2[4096];\n"
"    size_t n;\n"
"    int err = 0;\n"
"    while ((n = fread(buf2, 1, sizeof buf2, in)) > 0) {\n"
"        if (fwrite(buf2, 1, n, out) != n) { err = errno; break; }\n"
"    }\n"
"    fclose(in);\n"
"    fclose(out);\n"
"    if (err) {\n"
"        char buf[768];\n"
"        snprintf(buf, sizeof buf, \"could not copy file \\\"%s\\\" to \\\"%s\\\": %s\", src, dst, strerror(err));\n"
"        ro_fs_die(\"file\", buf);\n"
"    }\n"
"}\n"
"static void ro_fs_move(const char *src, const char *dst) {\n"
"    if (rename(src, dst) == 0) return;\n"
"    if (errno == EXDEV) {\n"
"        ro_fs_copy(src, dst);\n"
"        unlink(src);\n"
"        return;\n"
"    }\n"
"    char buf[768];\n"
"    snprintf(buf, sizeof buf, \"could not move file \\\"%s\\\" to \\\"%s\\\": %s\", src, dst, strerror(errno));\n"
"    ro_fs_die(\"file\", buf);\n"
"}\n"
"static void ro_fs_delete(const char *path) {\n"
"    if (unlink(path) != 0) {\n"
"        char buf[640];\n"
"        snprintf(buf, sizeof buf, \"could not delete file \\\"%s\\\": %s\", path, strerror(errno));\n"
"        ro_fs_die(\"file\", buf);\n"
"    }\n"
"}\n"
"static void ro_fs_mkdir_p(const char *path) {\n"
"    char buf[1024];\n"
"    snprintf(buf, sizeof buf, \"%s\", path);\n"
"    size_t len = strlen(buf);\n"
"    for (size_t i = 1; i <= len; i++) {\n"
"        if (buf[i] == '/' || buf[i] == 0) {\n"
"            char save = buf[i];\n"
"            buf[i] = 0;\n"
"            if (buf[0] && mkdir(buf, 0777) != 0 && errno != EEXIST) {\n"
"                char msg[768];\n"
"                snprintf(msg, sizeof msg, \"could not create folder \\\"%s\\\": %s\", path, strerror(errno));\n"
"                ro_fs_die(\"file\", msg);\n"
"            }\n"
"            buf[i] = save;\n"
"        }\n"
"    }\n"
"}\n"
"static void ro_fs_rmdir(const char *path) {\n"
"    if (rmdir(path) != 0) {\n"
"        char buf[640];\n"
"        snprintf(buf, sizeof buf, \"could not remove folder \\\"%s\\\": %s\", path, strerror(errno));\n"
"        ro_fs_die(\"file\", buf);\n"
"    }\n"
"}\n"
"static int64_t ro_fs_exists(const char *path) {\n"
"    return access(path, F_OK) == 0 ? 1 : 0;\n"
"}\n"
"static int64_t ro_fs_size(const char *path) {\n"
"    struct stat st;\n"
"    if (stat(path, &st) != 0) {\n"
"        char buf[640];\n"
"        snprintf(buf, sizeof buf, \"could not get size of file \\\"%s\\\": %s\", path, strerror(errno));\n"
"        ro_fs_die(\"file\", buf);\n"
"    }\n"
"    return (int64_t)st.st_size;\n"
"}\n"
"static void ro_fs_chdir(const char *path) {\n"
"    if (chdir(path) != 0) {\n"
"        char buf[640];\n"
"        snprintf(buf, sizeof buf, \"could not change folder to \\\"%s\\\": %s\", path, strerror(errno));\n"
"        ro_fs_die(\"file\", buf);\n"
"    }\n"
"}\n"
"static char *ro_fs_cwd(void) {\n"
"    char *cwd = getcwd(NULL, 0);\n"
"    return ro_str_box(cwd ? cwd : \"\");\n"
"}\n"
;

static const char EM_AI_PRELUDE[] =
"/* AI (ai import). Local-model HTTP client (Ollama-compatible) with a\n"
" * deterministic simulated mode (ROLANG_AI_SIM). Messages, exit codes\n"
" * and simulated replies mirror the interpreter in rolang.c exactly. */\n"
"#include <arpa/inet.h>\n"
"#include <netdb.h>\n"
"#include <sys/socket.h>\n"
"static char *ro_ai_model;\n"
"static char *ro_ai_embed_model;\n"
"static char *ro_ai_url;\n"
"static char *ro_ai_system;\n"
"static char **ro_ai_roles;\n"
"static char **ro_ai_texts;\n"
"static int64_t ro_ai_hist_n, ro_ai_hist_cap;\n"
"static int ro_ai_sim;\n"
"static int ro_ai_inited;\n"
"static void ro_ai_defaults(void) {\n"
"    if (ro_ai_inited) return;\n"
"    ro_ai_inited = 1;\n"
"    ro_ai_model = xstrdup2(\"llama3.2\");\n"
"    ro_ai_url = xstrdup2(\"http://127.0.0.1:11434\");\n"
"    const char *sim = getenv(\"ROLANG_AI_SIM\");\n"
"    ro_ai_sim = (sim && sim[0]) ? 1 : 0;\n"
"}\n"
"static _Noreturn void ro_ai_die(const char *kind, const char *msg) {\n"
"    int code = strcmp(kind, \"network\") == 0 ? 8 : 10;\n"
"    fprintf(stderr, \"error[%s]: %s\\n\", kind, msg);\n"
"    exit(code);\n"
"}\n"
"static void ro_ai_json_escape(StrBuf *sb, const char *s) {\n"
"    for (const unsigned char *p = (const unsigned char *)(s ? s : \"\"); *p; p++) {\n"
"        unsigned char c = *p;\n"
"        if (c == '\"') sb_puts(sb, \"\\\\\\\"\");\n"
"        else if (c == '\\\\') sb_puts(sb, \"\\\\\\\\\");\n"
"        else if (c == '\\n') sb_puts(sb, \"\\\\n\");\n"
"        else if (c == '\\r') sb_puts(sb, \"\\\\r\");\n"
"        else if (c == '\\t') sb_puts(sb, \"\\\\t\");\n"
"        else if (c < 0x20) {\n"
"            char tmp[8];\n"
"            snprintf(tmp, sizeof tmp, \"\\\\u%04x\", c);\n"
"            sb_puts(sb, tmp);\n"
"        } else sb_putc(sb, (char)c);\n"
"    }\n"
"}\n"
"static void ro_ai_utf8_put(StrBuf *sb, uint32_t cp) {\n"
"    if (cp < 0x80) sb_putc(sb, (char)cp);\n"
"    else if (cp < 0x800) {\n"
"        sb_putc(sb, (char)(0xC0 | (cp >> 6)));\n"
"        sb_putc(sb, (char)(0x80 | (cp & 0x3F)));\n"
"    } else if (cp < 0x10000) {\n"
"        sb_putc(sb, (char)(0xE0 | (cp >> 12)));\n"
"        sb_putc(sb, (char)(0x80 | ((cp >> 6) & 0x3F)));\n"
"        sb_putc(sb, (char)(0x80 | (cp & 0x3F)));\n"
"    } else {\n"
"        sb_putc(sb, (char)(0xF0 | (cp >> 18)));\n"
"        sb_putc(sb, (char)(0x80 | ((cp >> 12) & 0x3F)));\n"
"        sb_putc(sb, (char)(0x80 | ((cp >> 6) & 0x3F)));\n"
"        sb_putc(sb, (char)(0x80 | (cp & 0x3F)));\n"
"    }\n"
"}\n"
"static char *ro_ai_parse_json_string(const char *s, size_t *pos) {\n"
"    size_t i = *pos;\n"
"    if (s[i] != '\"') return NULL;\n"
"    i++;\n"
"    StrBuf sb = {0};\n"
"    while (s[i] && s[i] != '\"') {\n"
"        unsigned char c = (unsigned char)s[i];\n"
"        if (c == '\\\\') {\n"
"            i++;\n"
"            char e = s[i] ? s[i++] : 0;\n"
"            switch (e) {\n"
"                case 'n': sb_putc(&sb, '\\n'); break;\n"
"                case 't': sb_putc(&sb, '\\t'); break;\n"
"                case 'r': sb_putc(&sb, '\\r'); break;\n"
"                case 'b': sb_putc(&sb, '\\b'); break;\n"
"                case 'f': sb_putc(&sb, '\\f'); break;\n"
"                case 'u': {\n"
"                    uint32_t cp = 0;\n"
"                    for (int k = 0; k < 4 && isxdigit((unsigned char)s[i]); k++) {\n"
"                        cp = cp * 16 + (uint32_t)(isdigit((unsigned char)s[i]) ? s[i] - '0'\n"
"                                : (tolower((unsigned char)s[i]) - 'a' + 10));\n"
"                        i++;\n"
"                    }\n"
"                    ro_ai_utf8_put(&sb, cp);\n"
"                    break;\n"
"                }\n"
"                default: sb_putc(&sb, e); break;\n"
"            }\n"
"        } else {\n"
"            sb_putc(&sb, (char)c);\n"
"            i++;\n"
"        }\n"
"    }\n"
"    if (s[i] == '\"') i++;\n"
"    *pos = i;\n"
"    return sb.buf ? sb.buf : xstrdup2(\"\");\n"
"}\n"
"static char *ro_ai_json_content(const char *json) {\n"
"    const char *p = strstr(json, \"\\\"content\\\"\");\n"
"    if (!p) return NULL;\n"
"    p += strlen(\"\\\"content\\\"\");\n"
"    while (*p == ' ' || *p == '\\t') p++;\n"
"    if (*p != ':') return NULL;\n"
"    p++;\n"
"    while (*p == ' ' || *p == '\\t') p++;\n"
"    if (*p != '\"') return NULL;\n"
"    size_t pos = (size_t)(p - json);\n"
"    return ro_ai_parse_json_string(json, &pos);\n"
"}\n"
"typedef struct {\n"
"    char host[256];\n"
"    char port[16];\n"
"    char prefix[256];\n"
"} RoAiUrl;\n"
"static void ro_ai_parse_url(const char *url, RoAiUrl *out) {\n"
"    memset(out, 0, sizeof *out);\n"
"    snprintf(out->port, sizeof out->port, \"11434\");\n"
"    if (strncmp(url, \"http://\", 7) != 0) {\n"
"        char buf[640];\n"
"        snprintf(buf, sizeof buf, \"only http:// AI server URLs are supported: %s\", url);\n"
"        ro_ai_die(\"network\", buf);\n"
"    }\n"
"    const char *h = url + 7;\n"
"    const char *slash = strchr(h, '/');\n"
"    const char *hend = slash ? slash : h + strlen(h);\n"
"    const char *colon = NULL;\n"
"    for (const char *p = h; p < hend; p++) if (*p == ':') colon = p;\n"
"    if (colon) {\n"
"        snprintf(out->host, sizeof out->host, \"%.*s\", (int)(colon - h), h);\n"
"        snprintf(out->port, sizeof out->port, \"%.*s\", (int)(hend - colon - 1), colon + 1);\n"
"    } else {\n"
"        snprintf(out->host, sizeof out->host, \"%.*s\", (int)(hend - h), h);\n"
"    }\n"
"    if (slash) snprintf(out->prefix, sizeof out->prefix, \"%s\", slash);\n"
"    size_t pl = strlen(out->prefix);\n"
"    while (pl > 0 && out->prefix[pl - 1] == '/') out->prefix[--pl] = 0;\n"
"}\n"
"static int ro_ai_connect_raw(const RoAiUrl *u) {\n"
"    struct addrinfo hints;\n"
"    memset(&hints, 0, sizeof hints);\n"
"    hints.ai_family = AF_UNSPEC;\n"
"    hints.ai_socktype = SOCK_STREAM;\n"
"    struct addrinfo *res = NULL;\n"
"    if (getaddrinfo(u->host, u->port, &hints, &res) != 0 || !res) return -1;\n"
"    int fd = -1;\n"
"    for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {\n"
"        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);\n"
"        if (fd < 0) continue;\n"
"        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;\n"
"        close(fd);\n"
"        fd = -1;\n"
"    }\n"
"    freeaddrinfo(res);\n"
"    return fd;\n"
"}\n"
"static void ro_ai_hist_add(const char *role, const char *text) {\n"
"    if (ro_ai_hist_n >= ro_ai_hist_cap) {\n"
"        ro_ai_hist_cap = ro_ai_hist_cap ? ro_ai_hist_cap * 2 : 8;\n"
"        ro_ai_roles = xrealloc(ro_ai_roles, (size_t)ro_ai_hist_cap * sizeof(char *));\n"
"        ro_ai_texts = xrealloc(ro_ai_texts, (size_t)ro_ai_hist_cap * sizeof(char *));\n"
"    }\n"
"    ro_ai_roles[ro_ai_hist_n] = xstrdup2(role);\n"
"    ro_ai_texts[ro_ai_hist_n] = xstrdup2(text ? text : \"\");\n"
"    ro_ai_hist_n++;\n"
"}\n"
"static void ro_ai_forget(void) {\n"
"    ro_ai_defaults();\n"
"    for (int64_t i = 0; i < ro_ai_hist_n; i++) {\n"
"        free(ro_ai_roles[i]);\n"
"        free(ro_ai_texts[i]);\n"
"    }\n"
"    ro_ai_hist_n = 0;\n"
"}\n"
"static void ro_ai_feed(int stream, const char *data, size_t n,\n"
"                       StrBuf *body_all, StrBuf *reply, StrBuf *pending, size_t *consumed) {\n"
"    if (body_all) {\n"
"        char *tmp = xmalloc(n + 1);\n"
"        memcpy(tmp, data, n);\n"
"        tmp[n] = 0;\n"
"        sb_puts(body_all, tmp);\n"
"        free(tmp);\n"
"    }\n"
"    if (!stream) return;\n"
"    for (size_t i = 0; i < n; i++) sb_putc(pending, data[i]);\n"
"    for (;;) {\n"
"        char *start = pending->buf + *consumed;\n"
"        char *nl = strchr(start, '\\n');\n"
"        if (!nl) break;\n"
"        size_t linelen = (size_t)(nl - start) + 1;\n"
"        char *line = xmalloc(linelen + 1);\n"
"        memcpy(line, start, linelen);\n"
"        line[linelen] = 0;\n"
"        char *frag = ro_ai_json_content(line);\n"
"        if (frag) {\n"
"            fputs(frag, stdout);\n"
"            fflush(stdout);\n"
"            sb_puts(reply, frag);\n"
"            free(frag);\n"
"        }\n"
"        free(line);\n"
"        *consumed = (size_t)(nl - pending->buf) + 1;\n"
"    }\n"
"    if (*consumed > 65536) {\n"
"        size_t rest = pending->len - *consumed;\n"
"        memmove(pending->buf, pending->buf + *consumed, rest + 1);\n"
"        pending->len = rest;\n"
"        *consumed = 0;\n"
"    }\n"
"}\n"
"static void ro_ai_http_post(const char *path, const char *json, int stream,\n"
"                            StrBuf *body_out, StrBuf *reply_out) {\n"
"    RoAiUrl u;\n"
"    ro_ai_parse_url(ro_ai_url, &u);\n"
"    int fd = ro_ai_connect_raw(&u);\n"
"    if (fd < 0) {\n"
"        char buf[768];\n"
"        snprintf(buf, sizeof buf, \"could not reach the AI server at %s: %s\",\n"
"                 ro_ai_url, strerror(errno));\n"
"        ro_ai_die(\"network\", buf);\n"
"    }\n"
"    FILE *f = fdopen(fd, \"r+\");\n"
"    if (!f) ro_ai_die(\"network\", \"could not reach the AI server\");\n"
"    char req[1024];\n"
"    snprintf(req, sizeof req,\n"
"             \"POST %s%s HTTP/1.1\\r\\nHost: %s\\r\\nContent-Type: application/json\\r\\nContent-Length: %zu\\r\\nConnection: close\\r\\n\\r\\n\",\n"
"             u.prefix, path, u.host, strlen(json));\n"
"    fputs(req, f);\n"
"    fputs(json, f);\n"
"    fflush(f);\n"
"    char line[2048];\n"
"    int code = 0;\n"
"    if (!fgets(line, sizeof line, f) || sscanf(line, \"HTTP/%*s %d\", &code) != 1) {\n"
"        fclose(f);\n"
"        ro_ai_die(\"network\", \"AI server gave an unreadable reply\");\n"
"    }\n"
"    int chunked = 0;\n"
"    long clen = -1;\n"
"    char low[2048];\n"
"    while (fgets(line, sizeof line, f)) {\n"
"        if (strcmp(line, \"\\r\\n\") == 0 || strcmp(line, \"\\n\") == 0) break;\n"
"        for (size_t i = 0; line[i] && i < sizeof low - 1; i++)\n"
"            low[i] = (char)tolower((unsigned char)line[i]);\n"
"        low[sizeof low - 1] = 0;\n"
"        if (strstr(low, \"transfer-encoding:\") && strstr(low, \"chunked\")) chunked = 1;\n"
"        if (strstr(low, \"content-length:\")) clen = strtol(strchr(low, ':') + 1, NULL, 10);\n"
"    }\n"
"    if (code != 200) {\n"
"        char buf[256];\n"
"        snprintf(buf, sizeof buf, \"AI server returned HTTP %d\", code);\n"
"        fclose(f);\n"
"        ro_ai_die(\"network\", buf);\n"
"    }\n"
"    StrBuf pending = {0};\n"
"    size_t consumed = 0;\n"
"    char chunkbuf[8192];\n"
"    if (chunked) {\n"
"        for (;;) {\n"
"            if (!fgets(line, sizeof line, f)) break;\n"
"            long sz = strtol(line, NULL, 16);\n"
"            if (sz <= 0) {\n"
"                while (fgets(line, sizeof line, f)) {\n"
"                    if (strcmp(line, \"\\r\\n\") == 0 || strcmp(line, \"\\n\") == 0) break;\n"
"                }\n"
"                break;\n"
"            }\n"
"            long remaining = sz;\n"
"            while (remaining > 0) {\n"
"                size_t want = (size_t)remaining < sizeof chunkbuf ? (size_t)remaining : sizeof chunkbuf;\n"
"                size_t got = fread(chunkbuf, 1, want, f);\n"
"                if (got == 0) break;\n"
"                ro_ai_feed(stream, chunkbuf, got, body_out, reply_out, &pending, &consumed);\n"
"                remaining -= (long)got;\n"
"            }\n"
"            int c1 = fgetc(f);\n"
"            if (c1 == '\\r') (void)fgetc(f);\n"
"            else if (c1 != '\\n' && c1 != EOF) ungetc(c1, f);\n"
"        }\n"
"    } else {\n"
"        long remaining = clen;\n"
"        for (;;) {\n"
"            if (remaining == 0) break;\n"
"            size_t want = sizeof chunkbuf;\n"
"            if (remaining > 0 && (size_t)remaining < want) want = (size_t)remaining;\n"
"            size_t got = fread(chunkbuf, 1, want, f);\n"
"            if (got == 0) break;\n"
"            ro_ai_feed(stream, chunkbuf, got, body_out, reply_out, &pending, &consumed);\n"
"            if (remaining > 0) remaining -= (long)got;\n"
"        }\n"
"    }\n"
"    if (stream && pending.buf && consumed < pending.len) {\n"
"        char *frag = ro_ai_json_content(pending.buf + consumed);\n"
"        if (frag) {\n"
"            fputs(frag, stdout);\n"
"            fflush(stdout);\n"
"            sb_puts(reply_out, frag);\n"
"            free(frag);\n"
"        }\n"
"    }\n"
"    free(pending.buf);\n"
"    fclose(f);\n"
"}\n"
"static char *ro_ai_sim_reply(const char *prompt) {\n"
"    StrBuf sb = {0};\n"
"    sb_puts(&sb, \"simulated answer to: \");\n"
"    sb_puts(&sb, prompt ? prompt : \"\");\n"
"    return sb.buf ? sb.buf : xstrdup2(\"\");\n"
"}\n"
"static char *ro_ai_chat(const char *prompt, int stream) {\n"
"    ro_ai_defaults();\n"
"    if (ro_ai_sim) {\n"
"        char *raw = ro_ai_sim_reply(prompt);\n"
"        if (stream) {\n"
"            fputs(raw, stdout);\n"
"            fflush(stdout);\n"
"        }\n"
"        char *reply = ro_str_box(raw);\n"
"        free(raw);\n"
"        ro_ai_hist_add(\"user\", prompt);\n"
"        ro_ai_hist_add(\"assistant\", reply);\n"
"        return reply;\n"
"    }\n"
"    StrBuf js = {0};\n"
"    sb_puts(&js, \"{\\\"model\\\":\\\"\");\n"
"    ro_ai_json_escape(&js, ro_ai_model);\n"
"    sb_puts(&js, \"\\\",\\\"stream\\\":\");\n"
"    sb_puts(&js, stream ? \"true\" : \"false\");\n"
"    sb_puts(&js, \",\\\"messages\\\":[\");\n"
"    int first = 1;\n"
"    if (ro_ai_system && ro_ai_system[0]) {\n"
"        sb_puts(&js, \"{\\\"role\\\":\\\"system\\\",\\\"content\\\":\\\"\");\n"
"        ro_ai_json_escape(&js, ro_ai_system);\n"
"        sb_puts(&js, \"\\\"}\");\n"
"        first = 0;\n"
"    }\n"
"    for (int64_t i = 0; i < ro_ai_hist_n; i++) {\n"
"        if (!first) sb_putc(&js, ',');\n"
"        first = 0;\n"
"        sb_puts(&js, \"{\\\"role\\\":\\\"\");\n"
"        ro_ai_json_escape(&js, ro_ai_roles[i]);\n"
"        sb_puts(&js, \"\\\",\\\"content\\\":\\\"\");\n"
"        ro_ai_json_escape(&js, ro_ai_texts[i]);\n"
"        sb_puts(&js, \"\\\"}\");\n"
"    }\n"
"    if (!first) sb_putc(&js, ',');\n"
"    sb_puts(&js, \"{\\\"role\\\":\\\"user\\\",\\\"content\\\":\\\"\");\n"
"    ro_ai_json_escape(&js, prompt ? prompt : \"\");\n"
"    sb_puts(&js, \"\\\"}]}\");\n"
"    StrBuf body = {0}, reply = {0};\n"
"    ro_ai_http_post(\"/api/chat\", js.buf, stream,\n"
"                    stream ? NULL : &body, stream ? &reply : NULL);\n"
"    free(js.buf);\n"
"    char *text = NULL;\n"
"    if (stream) {\n"
"        text = reply.buf ? reply.buf : xstrdup2(\"\");\n"
"    } else {\n"
"        text = ro_ai_json_content(body.buf ? body.buf : \"\");\n"
"        if (!text) {\n"
"            free(body.buf);\n"
"            ro_ai_die(\"network\", \"AI server gave an unreadable reply\");\n"
"        }\n"
"    }\n"
"    free(body.buf);\n"
"    ro_ai_hist_add(\"user\", prompt);\n"
"    ro_ai_hist_add(\"assistant\", text);\n"
"    char *boxed = ro_str_box(text);\n"
"    free(text);\n"
"    return boxed;\n"
"}\n"
"static double *ro_ai_embed(const char *text, int64_t *out_n) {\n"
"    ro_ai_defaults();\n"
"    if (ro_ai_sim) {\n"
"        uint64_t h = 1469598103934665603ULL;\n"
"        for (const unsigned char *p = (const unsigned char *)(text ? text : \"\"); *p; p++) {\n"
"            h ^= (uint64_t)*p;\n"
"            h *= 1099511628211ULL;\n"
"        }\n"
"        double *out = xmalloc(sizeof(double) * 8);\n"
"        for (int i = 0; i < 8; i++) {\n"
"            h ^= h >> 33;\n"
"            h *= 0xff51afd7ed558ccdULL;\n"
"            h ^= h >> 33;\n"
"            out[i] = (double)((h >> 11) % 2000) / 1000.0 - 1.0;\n"
"        }\n"
"        *out_n = 8;\n"
"        return out;\n"
"    }\n"
"    const char *model = ro_ai_embed_model ? ro_ai_embed_model : ro_ai_model;\n"
"    StrBuf js = {0};\n"
"    sb_puts(&js, \"{\\\"model\\\":\\\"\");\n"
"    ro_ai_json_escape(&js, model);\n"
"    sb_puts(&js, \"\\\",\\\"input\\\":\\\"\");\n"
"    ro_ai_json_escape(&js, text ? text : \"\");\n"
"    sb_puts(&js, \"\\\"}\");\n"
"    StrBuf body = {0};\n"
"    ro_ai_http_post(\"/api/embed\", js.buf, 0, &body, NULL);\n"
"    free(js.buf);\n"
"    const char *b = body.buf ? body.buf : \"\";\n"
"    const char *key = strstr(b, \"\\\"embedding\");\n"
"    if (!key) key = strstr(b, \"\\\"embeddings\\\"\");\n"
"    const char *open = key ? strchr(key, '[') : NULL;\n"
"    if (!open) {\n"
"        free(body.buf);\n"
"        ro_ai_die(\"network\", \"AI server gave an unreadable reply\");\n"
"    }\n"
"    if (strstr(b, \"\\\"embeddings\\\"\") == key) {\n"
"        const char *inner = strchr(open + 1, '[');\n"
"        if (inner && (!strchr(open + 1, ']') || inner < strchr(open + 1, ']'))) open = inner;\n"
"    }\n"
"    double *out = NULL;\n"
"    int64_t n = 0, cap = 0;\n"
"    const char *p = open + 1;\n"
"    while (*p && *p != ']') {\n"
"        while (*p == ' ' || *p == ',' || *p == '\\n' || *p == '\\t' || *p == '\\r') p++;\n"
"        if (*p == ']' || !*p) break;\n"
"        char *endp = NULL;\n"
"        double v = strtod(p, &endp);\n"
"        if (endp == p) break;\n"
"        if (n >= cap) {\n"
"            cap = cap ? cap * 2 : 16;\n"
"            out = xrealloc(out, (size_t)cap * sizeof(double));\n"
"        }\n"
"        out[n++] = v;\n"
"        p = endp;\n"
"    }\n"
"    free(body.buf);\n"
"    *out_n = n;\n"
"    return out;\n"
"}\n"
"static double ro_ai_cosine(const double *a, int64_t n, const double *b, int64_t m) {\n"
"    if (n != m) {\n"
"        char buf[256];\n"
"        snprintf(buf, sizeof buf, \"cannot compare embeddings of different sizes (%lld and %lld)\",\n"
"                 (long long)n, (long long)m);\n"
"        ro_ai_die(\"state\", buf);\n"
"    }\n"
"    double dot = 0, na = 0, nb = 0;\n"
"    for (int64_t i = 0; i < n; i++) {\n"
"        dot += a[i] * b[i];\n"
"        na += a[i] * a[i];\n"
"        nb += b[i] * b[i];\n"
"    }\n"
"    double den = sqrt(na) * sqrt(nb);\n"
"    if (den == 0) return 0.0;\n"
"    return dot / den;\n"
"}\n"
"static const char *ro_ai_status_str(void) {\n"
"    ro_ai_defaults();\n"
"    if (ro_ai_sim) return \"simulated\";\n"
"    RoAiUrl u;\n"
"    ro_ai_parse_url(ro_ai_url, &u);\n"
"    int fd = ro_ai_connect_raw(&u);\n"
"    if (fd < 0) return \"offline\";\n"
"    FILE *f = fdopen(fd, \"r+\");\n"
"    if (!f) { close(fd); return \"offline\"; }\n"
"    char req[512];\n"
"    snprintf(req, sizeof req,\n"
"             \"GET %s/api/tags HTTP/1.1\\r\\nHost: %s\\r\\nConnection: close\\r\\n\\r\\n\",\n"
"             u.prefix, u.host);\n"
"    fputs(req, f);\n"
"    fflush(f);\n"
"    char line[256];\n"
"    int code = 0;\n"
"    int ok = fgets(line, sizeof line, f) && sscanf(line, \"HTTP/%*s %d\", &code) == 1 && code == 200;\n"
"    fclose(f);\n"
"    return ok ? \"online\" : \"offline\";\n"
"}\n"
"static void ro_ai_set_model(const char *name, const char *url) {\n"
"    ro_ai_defaults();\n"
"    free(ro_ai_model);\n"
"    ro_ai_model = xstrdup2(name ? name : \"\");\n"
"    if (url) {\n"
"        free(ro_ai_url);\n"
"        ro_ai_url = xstrdup2(url);\n"
"    }\n"
"}\n"
"static void ro_ai_set_embed_model(const char *name) {\n"
"    ro_ai_defaults();\n"
"    free(ro_ai_embed_model);\n"
"    ro_ai_embed_model = xstrdup2(name ? name : \"\");\n"
"}\n"
"static void ro_ai_set_system(const char *text) {\n"
"    ro_ai_defaults();\n"
"    free(ro_ai_system);\n"
"    ro_ai_system = xstrdup2(text ? text : \"\");\n"
"}\n"
;

static const char EM_SQL_PRELUDE[] =
"/* SQL (sql import). SQLite is loaded with dlopen at runtime, so\n"
" * programs that do not use the sql import never depend on it.\n"
" * Messages and exit codes mirror the interpreter in rolang.c. */\n"
"#include <dlfcn.h>\n"
"typedef struct RoSqlApi {\n"
"    void *handle;\n"
"    int (*p_open)(const char *, void **);\n"
"    int (*p_close)(void *);\n"
"    int (*p_prepare)(void *, const char *, int, void **, const char **);\n"
"    int (*p_step)(void *);\n"
"    int (*p_finalize)(void *);\n"
"    int (*p_reset)(void *);\n"
"    int (*p_clear_bindings)(void *);\n"
"    int (*p_col_count)(void *);\n"
"    const char *(*p_col_name)(void *, int);\n"
"    int (*p_col_type)(void *, int);\n"
"    int64_t (*p_col_int)(void *, int);\n"
"    double (*p_col_double)(void *, int);\n"
"    const unsigned char *(*p_col_text)(void *, int);\n"
"    int (*p_bind_text)(void *, int, const char *, int, void *);\n"
"    int (*p_bind_int)(void *, int, int64_t);\n"
"    int (*p_bind_double)(void *, int, double);\n"
"    int (*p_bind_null)(void *, int);\n"
"    const char *(*p_errmsg)(void *);\n"
"} RoSqlApi;\n"
"static RoSqlApi ro_sql;\n"
"static void *ro_sqldb;\n"
"static int ro_sql_tried;\n"
"static _Noreturn void ro_sql_die(const char *kind, const char *msg);\n"
"static _Noreturn void ro_sql_die(const char *kind, const char *msg) {\n"
"    int code = strcmp(kind, \"file\") == 0 ? 2 : 10;\n"
"    fprintf(stderr, \"error[%s]: %s\\n\", kind, msg);\n"
"    exit(code);\n"
"}\n"
"static void ro_sql_die_err(void) {\n"
"    const char *m = ro_sqldb ? ro_sql.p_errmsg(ro_sqldb) : \"no database is open\";\n"
"    char buf[640];\n"
"    snprintf(buf, sizeof buf, \"sql error: %s\", m ? m : \"unknown error\");\n"
"    ro_sql_die(\"state\", buf);\n"
"}\n"
"static void ro_sql_load(void);\n"
"static void ro_sql_load(void) {\n"
"    if (ro_sql_tried) return;\n"
"    ro_sql_tried = 1;\n"
"    memset(&ro_sql, 0, sizeof ro_sql);\n"
"    ro_sql.handle = dlopen(\"libsqlite3.so.0\", RTLD_NOW);\n"
"    if (!ro_sql.handle) ro_sql.handle = dlopen(\"libsqlite3.so\", RTLD_NOW);\n"
"    if (!ro_sql.handle) ro_sql.handle = dlopen(\"libsqlite3.dylib\", RTLD_NOW);\n"
"    if (!ro_sql.handle) ro_sql.handle = dlopen(\"/usr/lib/libsqlite3.dylib\", RTLD_NOW);\n"
"    if (!ro_sql.handle)\n"
"        ro_sql_die(\"state\", \"could not load libsqlite3\");\n"
"#define RO_SQL_SYM(field, sym) do { \\\n"
"    *(void **)&ro_sql.field = dlsym(ro_sql.handle, sym); \\\n"
"    if (!ro_sql.field) ro_sql_die(\"state\", \"could not load libsqlite3\"); \\\n"
"} while (0)\n"
"    RO_SQL_SYM(p_open, \"sqlite3_open\");\n"
"    RO_SQL_SYM(p_close, \"sqlite3_close\");\n"
"    RO_SQL_SYM(p_prepare, \"sqlite3_prepare_v2\");\n"
"    RO_SQL_SYM(p_step, \"sqlite3_step\");\n"
"    RO_SQL_SYM(p_finalize, \"sqlite3_finalize\");\n"
"    RO_SQL_SYM(p_reset, \"sqlite3_reset\");\n"
"    RO_SQL_SYM(p_clear_bindings, \"sqlite3_clear_bindings\");\n"
"    RO_SQL_SYM(p_col_count, \"sqlite3_column_count\");\n"
"    RO_SQL_SYM(p_col_name, \"sqlite3_column_name\");\n"
"    RO_SQL_SYM(p_col_type, \"sqlite3_column_type\");\n"
"    RO_SQL_SYM(p_col_int, \"sqlite3_column_int64\");\n"
"    RO_SQL_SYM(p_col_double, \"sqlite3_column_double\");\n"
"    RO_SQL_SYM(p_col_text, \"sqlite3_column_text\");\n"
"    RO_SQL_SYM(p_bind_text, \"sqlite3_bind_text\");\n"
"    RO_SQL_SYM(p_bind_int, \"sqlite3_bind_int64\");\n"
"    RO_SQL_SYM(p_bind_double, \"sqlite3_bind_double\");\n"
"    RO_SQL_SYM(p_bind_null, \"sqlite3_bind_null\");\n"
"    RO_SQL_SYM(p_errmsg, \"sqlite3_errmsg\");\n"
"#undef RO_SQL_SYM\n"
"}\n"
"static char *ro_sql_cache_sql;\n"
"static const char *ro_sql_cache_ptr;\n"
"static void *ro_sql_cache_stmt;\n"
"static void ro_sql_cache_drop(void) {\n"
"    if (ro_sql_cache_stmt) { ro_sql.p_finalize(ro_sql_cache_stmt); ro_sql_cache_stmt = NULL; }\n"
"    free(ro_sql_cache_sql); ro_sql_cache_sql = NULL; ro_sql_cache_ptr = NULL;\n"
"}\n"
"static void ro_sql_open(const char *path) {\n"
"    ro_sql_load();\n"
"    ro_sql_cache_drop();\n"
"    if (ro_sqldb) { ro_sql.p_close(ro_sqldb); ro_sqldb = NULL; }\n"
"    if (ro_sql.p_open(path ? path : \"\", &ro_sqldb) != 0) {\n"
"        char buf[640];\n"
"        const char *m = ro_sqldb ? ro_sql.p_errmsg(ro_sqldb) : \"cannot open\";\n"
"        snprintf(buf, sizeof buf, \"could not open database \\\"%s\\\": %s\",\n"
"                 path ? path : \"\", m ? m : \"cannot open\");\n"
"        if (ro_sqldb) { ro_sql.p_close(ro_sqldb); ro_sqldb = NULL; }\n"
"        ro_sql_die(\"file\", buf);\n"
"    }\n"
"}\n"
"static void ro_sql_close(void) {\n"
"    ro_sql_load();\n"
"    ro_sql_cache_drop();\n"
"    if (ro_sqldb) { ro_sql.p_close(ro_sqldb); ro_sqldb = NULL; }\n"
"}\n"
"static void *ro_sql_prepare(const char *sql) {\n"
"    ro_sql_load();\n"
"    if (!ro_sqldb)\n"
"        ro_sql_die(\"state\", \"no database is open (use open_database first)\");\n"
"    void *stmt = NULL;\n"
"    if (ro_sql.p_prepare(ro_sqldb, sql, -1, &stmt, NULL) != 0 || !stmt)\n"
"        ro_sql_die_err();\n"
"    return stmt;\n"
"}\n"
"/* One-entry prepared-statement cache for repeated INSERTs in loops:\n"
" * preparing per row dominated the sql import's cost. The cached\n"
" * statement is reset (not finalized) between uses and dropped on\n"
" * database open/close. */\n"
"RO_INLINE void *ro_sql_prepare_cached(const char *sql) {\n"
"    if (ro_sql_cache_stmt && (sql == ro_sql_cache_ptr || (ro_sql_cache_sql && !strcmp(ro_sql_cache_sql, sql)))) {\n"
"        ro_sql.p_reset(ro_sql_cache_stmt);   /* callers rebind every parameter */\n"
"        return ro_sql_cache_stmt;\n"
"    }\n"
"    ro_sql_cache_drop();\n"
"    void *stmt = ro_sql_prepare(sql);\n"
"    ro_sql_cache_sql = xstrdup2(sql);\n"
"    ro_sql_cache_ptr = sql;\n"
"    ro_sql_cache_stmt = stmt;\n"
"    return stmt;\n"
"}\n"
"static void ro_sql_exec(const char *sql) {\n"
"    void *stmt = ro_sql_prepare(sql);\n"
"    while (ro_sql.p_step(stmt) == 100) { }\n"
"    ro_sql.p_finalize(stmt);\n"
"}\n"
"RO_INLINE int ro_sql_step(void *stmt) {\n"
"    int rc = ro_sql.p_step(stmt);\n"
"    if (rc != 100 && rc != 101) {\n"
"        ro_sql.p_finalize(stmt);\n"
"        ro_sql_die_err();\n"
"    }\n"
"    return rc;\n"
"}\n"
"static void ro_sql_finalize(void *stmt) {\n"
"    ro_sql.p_finalize(stmt);\n"
"}\n"
"RO_INLINE void ro_sql_bind_int(void *stmt, int idx, int64_t v) {\n"
"    if (ro_sql.p_bind_int(stmt, idx, v) != 0) ro_sql_die_err();\n"
"}\n"
"RO_INLINE void ro_sql_bind_double(void *stmt, int idx, double v) {\n"
"    if (ro_sql.p_bind_double(stmt, idx, v) != 0) ro_sql_die_err();\n"
"}\n"
"RO_INLINE void ro_sql_bind_text(void *stmt, int idx, const char *v) {\n"
"    if (ro_sql.p_bind_text(stmt, idx, v ? v : \"\", -1, (void *)-1) != 0) ro_sql_die_err();\n"
"}\n"
"static RoVal ro_sql_column(void *stmt, int col) {\n"
"    switch (ro_sql.p_col_type(stmt, col)) {\n"
"        case 1: return ro_int(ro_sql.p_col_int(stmt, col));\n"
"        case 2: return ro_flt(ro_sql.p_col_double(stmt, col));\n"
"        case 3: case 4: {\n"
"            const unsigned char *t = ro_sql.p_col_text(stmt, col);\n"
"            return ro_str(ro_str_box(t ? (const char *)t : \"\"));\n"
"        }\n"
"        default: return ro_str(ro_str_box(\"\"));\n"
"    }\n"
"}\n"
;

static const char EM_SYSPROC_PRELUDE[] =
"/* Systemproc (systemproc import): Python os/sys/platform in English.\n"
" * Messages mirror the interpreter in rolang.c exactly. */\n"
"#include <dirent.h>\n"
"#include <pwd.h>\n"
"#include <time.h>\n"
"#include <sys/utsname.h>\n"
"static _Noreturn void ro_sys_die_file(const char *msg) {\n"
"    fprintf(stderr, \"error[file]: %s\\n\", msg);\n"
"    exit(2);\n"
"}\n"
"static void ro_sys_stat_or_die(const char *path, struct stat *st) {\n"
"    if (stat(path, st) != 0) {\n"
"        char buf[640];\n"
"        snprintf(buf, sizeof buf, \"could not stat file \\\"%s\\\": %s\", path, strerror(errno));\n"
"        ro_sys_die_file(buf);\n"
"    }\n"
"}\n"
"static const char *ro_sys_uname_field(int which) {\n"
"    static char buf[256];\n"
"    static struct utsname un;\n"
"    static int loaded;\n"
"    if (!loaded) {\n"
"        memset(&un, 0, sizeof un);\n"
"        (void)uname(&un);\n"
"        loaded = 1;\n"
"    }\n"
"    const char *src = which == 0 ? un.sysname : which == 1 ? un.machine :\n"
"                      which == 2 ? un.nodename : which == 3 ? un.release : un.version;\n"
"    snprintf(buf, sizeof buf, \"%s\", src);\n"
"    return buf;\n"
"}\n"
"static const char *ro_sys_platform(void) {\n"
"    static char low[256];\n"
"    const char *s = ro_sys_uname_field(0);\n"
"    size_t i = 0;\n"
"    for (; s[i] && i < sizeof low - 1; i++) low[i] = (char)tolower((unsigned char)s[i]);\n"
"    low[i] = 0;\n"
"    return low;\n"
"}\n"
"static int64_t ro_sys_processor_count(void) {\n"
"    long n = sysconf(_SC_NPROCESSORS_ONLN);\n"
"    return n > 0 ? (int64_t)n : 1;\n"
"}\n"
"static char *ro_sys_home(void) {\n"
"    const char *home = getenv(\"HOME\");\n"
"    if (!home || !home[0]) {\n"
"        struct passwd *pw = getpwuid(getuid());\n"
"        home = pw ? pw->pw_dir : \"\";\n"
"    }\n"
"    return ro_str_box(home);\n"
"}\n"
"static char *ro_sys_cwd(void) {\n"
"    char *cwd = getcwd(NULL, 0);\n"
"    char *r = ro_str_box(cwd ? cwd : \"\");\n"
"    free(cwd);\n"
"    return r;\n"
"}\n"
"static char *ro_sys_env_get(const char *key) {\n"
"    const char *v = getenv(key ? key : \"\");\n"
"    return ro_str_box(v ? v : \"\");\n"
"}\n"
"static void ro_sys_env_set(const char *key, const char *val) {\n"
"    setenv(key ? key : \"\", val ? val : \"\", 1);\n"
"}\n"
"static int64_t ro_sys_is_file(const char *path) {\n"
"    struct stat st;\n"
"    return (stat(path, &st) == 0 && S_ISREG(st.st_mode)) ? 1 : 0;\n"
"}\n"
"static int64_t ro_sys_is_folder(const char *path) {\n"
"    struct stat st;\n"
"    return (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) ? 1 : 0;\n"
"}\n"
"static int64_t ro_sys_mtime(const char *path) {\n"
"    struct stat st;\n"
"    ro_sys_stat_or_die(path, &st);\n"
"    return (int64_t)st.st_mtime;\n"
"}\n"
"static char *ro_sys_join_plain(const char *a, const char *b) {\n"
"    if (!a || !a[0]) return xstrdup2(b ? b : \"\");\n"
"    if (!b || !b[0]) return xstrdup2(a);\n"
"    if (b[0] == '/') return xstrdup2(b);\n"
"    size_t la = strlen(a), lb = strlen(b);\n"
"    char *out = xmalloc(la + lb + 2);\n"
"    memcpy(out, a, la);\n"
"    size_t pos = la;\n"
"    if (a[la - 1] != '/') out[pos++] = '/';\n"
"    memcpy(out + pos, b, lb + 1);\n"
"    return out;\n"
"}\n"
"static char *ro_sys_join(const char *a, const char *b) {\n"
"    /* Boxed join in ONE allocation (was plain alloc + box copy). */\n"
"    if (!a || !a[0]) return ro_str_box(b ? b : \"\");\n"
"    if (!b || !b[0]) return ro_str_box(a);\n"
"    if (b[0] == '/') return ro_str_box(b);\n"
"    size_t la = strlen(a), lb = strlen(b);\n"
"    int slash = a[la - 1] != '/';\n"
"    RoStrHdr *h = xmalloc(sizeof(RoStrHdr) + la + lb + 2);\n"
"    h->refcount = 1; h->cap = (int64_t)(la + lb + slash); h->cplen = -1;\n"
"    memcpy(h->data, a, la);\n"
"    size_t pos = la;\n"
"    if (slash) h->data[pos++] = '/';\n"
"    memcpy(h->data + pos, b, lb);\n"
"    h->len = (int64_t)(pos + lb);\n"
"    h->data[h->len] = 0;\n"
"    return h->data;\n"
"}\n"
"static char *ro_sys_dirname(const char *path) {\n"
"    /* Single exact-size box, no duplicate strings (was 3 allocs). */\n"
"    const char *p = path ? path : \"\";\n"
"    size_t len = strlen(p);\n"
"    while (len > 1 && p[len - 1] == '/') len--;\n"
"    const char *slash = NULL;\n"
"    for (size_t i = len; i > 0; i--) if (p[i - 1] == '/') { slash = p + i - 1; break; }\n"
"    if (!slash) return ro_str_box(\".\");\n"
"    if (slash == p) return ro_str_box(\"/\");\n"
"    return ro_str_box_n(p, (size_t)(slash - p));\n"
"}\n"
"static char *ro_sys_basename(const char *path) {\n"
"    const char *p = path ? path : \"\";\n"
"    size_t len = strlen(p);\n"
"    while (len > 0 && p[len - 1] == '/') len--;\n"
"    size_t start = 0;\n"
"    for (size_t i = len; i > 0; i--) if (p[i - 1] == '/') { start = i; break; }\n"
"    return ro_str_box_n(p + start, len - start);\n"
"}\n"
"static char *ro_sys_abspath(const char *path) {\n"
"    if (path && path[0] == '/') return ro_str_box(path);\n"
"    char *cwd = getcwd(NULL, 0);\n"
"    char *joined = ro_sys_join_plain(cwd ? cwd : \".\", path);\n"
"    free(cwd);\n"
"    char *boxed = ro_str_box(joined);\n"
"    free(joined);\n"
"    return boxed;\n"
"}\n"
"static void ro_sys_chdir(const char *path) {\n"
"    if (chdir(path ? path : \"\") != 0) {\n"
"        char buf[640];\n"
"        snprintf(buf, sizeof buf, \"could not change folder to \\\"%s\\\": %s\", path, strerror(errno));\n"
"        ro_sys_die_file(buf);\n"
"    }\n"
"}\n"
"static int64_t ro_sys_run(const char *cmd) {\n"
"    int rc = system(cmd ? cmd : \"\");\n"
"    if (rc == -1) return 127;\n"
"    if (WIFEXITED(rc)) return (int64_t)WEXITSTATUS(rc);\n"
"    if (WIFSIGNALED(rc)) return (int64_t)(128 + WTERMSIG(rc));\n"
"    return 127;\n"
"}\n"
"static _Noreturn void ro_sys_exit(int64_t code) {\n"
"    fflush(stdout);\n"
"    exit((int)code);\n"
"}\n"
"static void ro_sys_sleep_ms(int64_t ms) {\n"
"    if (ms <= 0) return;\n"
"    struct timespec ts;\n"
"    ts.tv_sec = (time_t)(ms / 1000);\n"
"    ts.tv_nsec = (long)((ms % 1000) * 1000000L);\n"
"    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) { }\n"
"}\n"
"static char **ro_sys_arguments(int64_t *out_n) {\n"
"    int64_t n = ro_argc > 1 ? (int64_t)ro_argc - 1 : 0;\n"
"    char **arr = xmalloc(sizeof(char *) * (size_t)(n > 0 ? n : 1));\n"
"    for (int64_t i = 0; i < n; i++)\n"
"        arr[i] = xstrdup2(ro_argv[i + 1] ? ro_argv[i + 1] : \"\");\n"
"    *out_n = n;\n"
"    return arr;\n"
"}\n"
"static int ro_sys_name_cmp(const void *a, const void *b) {\n"
"    return strcmp(*(char *const *)a, *(char *const *)b);\n"
"}\n"
"typedef struct { char **items; int64_t n, cap; } RoSysWalk;\n"
"static void ro_sys_walk_into(const char *dir, RoSysWalk *w) {\n"
"    DIR *d = opendir(dir);\n"
"    if (!d) return;\n"
"    char **names = NULL;\n"
"    int64_t n = 0, cap = 0;\n"
"    struct dirent *de;\n"
"    while ((de = readdir(d)) != NULL) {\n"
"        if (strcmp(de->d_name, \".\") == 0 || strcmp(de->d_name, \"..\") == 0) continue;\n"
"        if (n >= cap) { cap = cap ? cap * 2 : 16; names = xrealloc(names, (size_t)cap * sizeof(char *)); }\n"
"        names[n++] = xstrdup2(de->d_name);\n"
"    }\n"
"    closedir(d);\n"
"    qsort(names, (size_t)n, sizeof(char *), ro_sys_name_cmp);\n"
"    for (int64_t i = 0; i < n; i++) {\n"
"        char *full = ro_sys_join_plain(dir, names[i]);\n"
"        struct stat st;\n"
"        if (stat(full, &st) == 0 && S_ISDIR(st.st_mode)) {\n"
"            ro_sys_walk_into(full, w);\n"
"        } else {\n"
"            if (w->n >= w->cap) {\n"
"                w->cap = w->cap ? w->cap * 2 : 16;\n"
"                w->items = xrealloc(w->items, (size_t)w->cap * sizeof(char *));\n"
"            }\n"
"            w->items[w->n++] = full;\n"
"            full = NULL;\n"
"        }\n"
"        free(full);\n"
"        free(names[i]);\n"
"    }\n"
"    free(names);\n"
"}\n"
"static char **ro_sys_walk(const char *dir, int64_t *out_n) {\n"
"    RoSysWalk w;\n"
"    memset(&w, 0, sizeof w);\n"
"    ro_sys_walk_into(dir ? dir : \".\", &w);\n"
"    *out_n = w.n;\n"
"    return w.items;\n"
"}\n"
;

static const char EM_CODE_PRELUDE[] =
"/* Code mod (foreign blocks). Executes the captured source with the\n"
" * real toolchain (python3 / cc / c++ / dotnet / go build / rustc).\n"
" * Compiled languages are cached by content hash under\n"
" * $TMPDIR/rolang_code_cache so repeat runs skip recompiling.\n"
" * Mirrors the interpreter implementation in rolang.c. */\n"
"#include <signal.h>\n"
"static char *ro_code_cur_plain;\n"
"static _Noreturn void ro_code_die_msg(const char *msg) {\n"
"    fprintf(stderr, \"error[state]: %s\\n\", msg);\n"
"    exit(10);\n"
"}\n"
"static int ro_code_decode(int rc) {\n"
"    if (rc == -1) return 127;\n"
"    if (WIFEXITED(rc)) return WEXITSTATUS(rc);\n"
"    if (WIFSIGNALED(rc)) return 128 + WTERMSIG(rc);\n"
"    return 127;\n"
"}\n"
"/* Run a foreign program directly (fork/exec) instead of through a\n"
" * shell: repeat code-mod runs skip the /bin/sh layer entirely.\n"
" * Falls back to system(shell_cmd) where fork is unavailable.\n"
" * Returns the same decoded status ro_code_decode produces. */\n"
"static int ro_code_spawn(const char *prog, char *const argv[], const char *shell_cmd) {\n"
"#if defined(_WIN32)\n"
"    (void)prog; (void)argv;\n"
"    return ro_code_decode(system(shell_cmd));\n"
"#else\n"
"    fflush(stdout);\n"
"    fflush(stderr);\n"
"    pid_t pid = fork();\n"
"    if (pid < 0) return ro_code_decode(system(shell_cmd));\n"
"    if (pid == 0) {\n"
"        execvp(prog, argv);\n"
"        _exit(127);\n"
"    }\n"
"    void (*old_int)(int) = signal(SIGINT, SIG_IGN);\n"
"    void (*old_quit)(int) = signal(SIGQUIT, SIG_IGN);\n"
"    int status = 0, rc;\n"
"    do { rc = waitpid(pid, &status, 0); } while (rc < 0 && errno == EINTR);\n"
"    signal(SIGINT, old_int);\n"
"    signal(SIGQUIT, old_quit);\n"
"    if (rc < 0) return 127;\n"
"    if (WIFEXITED(status)) return WEXITSTATUS(status);\n"
"    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);\n"
"    return 127;\n"
"#endif\n"
"}\n"
"static void ro_code_write_file(const char *path, const char *content) {\n"
"    FILE *f = fopen(path, \"w\");\n"
"    if (!f) ro_code_die_msg(\"could not write a temporary code file\");\n"
"    fputs(content ? content : \"\", f);\n"
"    fclose(f);\n"
"}\n"
"static unsigned long long ro_code_hash64(const char *lang, const char *code) {\n"
"    uint64_t h = 1469598103934665603ULL;\n"
"    for (const unsigned char *p = (const unsigned char *)(lang ? lang : \"\"); *p; p++) {\n"
"        h ^= (uint64_t)*p;\n"
"        h *= 1099511628211ULL;\n"
"    }\n"
"    h ^= 0xffULL;\n"
"    h *= 1099511628211ULL;\n"
"    for (const unsigned char *p = (const unsigned char *)(code ? code : \"\"); *p; p++) {\n"
"        h ^= (uint64_t)*p;\n"
"        h *= 1099511628211ULL;\n"
"    }\n"
"    return (unsigned long long)h;\n"
"}\n"
"static void ro_code_cache_dir(char *out, size_t cap) {\n"
"    const char *tmp = getenv(\"TMPDIR\");\n"
"    if (!tmp || !tmp[0]) tmp = \"/tmp\";\n"
"    snprintf(out, cap, \"%s/rolang_code_cache\", tmp);\n"
"    mkdir(out, 0777);\n"
"}\n"
"static char *ro_code_current(void) {\n"
"    return ro_str_box(ro_code_cur_plain ? ro_code_cur_plain : \"\");\n"
"}\n"
"static void ro_code_run(const char *lang, const char *code) {\n"
"    free(ro_code_cur_plain);\n"
"    ro_code_cur_plain = xstrdup2(code ? code : \"\");\n"
"    /* Web languages are captured, never executed (web_dev mod). */\n"
"    if (strcmp(lang, \"html\") == 0 || strcmp(lang, \"css\") == 0 ||\n"
"        strcmp(lang, \"javascript\") == 0) return;\n"
"    static int counter;\n"
"    int id = counter++;\n"
"    char base[128];\n"
"    snprintf(base, sizeof base, \"/tmp/rolang_code_%ld_%d\", (long)getpid(), id);\n"
"    char cmd[1536];\n"
"    if (strcmp(lang, \"python\") == 0) {\n"
"        char path[160];\n"
"        snprintf(path, sizeof path, \"%s.py\", base);\n"
"        ro_code_write_file(path, code);\n"
"        snprintf(cmd, sizeof cmd, \"python3 '%s'\", path);\n"
"        char *py_argv[] = { \"python3\", path, NULL };\n"
"        int rc = ro_code_spawn(\"python3\", py_argv, cmd);\n"
"        unlink(path);\n"
"        if (rc != 0) {\n"
"            char buf[256];\n"
"            snprintf(buf, sizeof buf, \"python code exited with %d\", rc);\n"
"            ro_code_die_msg(buf);\n"
"        }\n"
"        return;\n"
"    }\n"
"    if (strcmp(lang, \"c\") == 0 || strcmp(lang, \"c++\") == 0 ||\n"
"        strcmp(lang, \"rust\") == 0 || strcmp(lang, \"golang\") == 0) {\n"
"        const char *ext = strcmp(lang, \"c\") == 0 ? \"c\" :\n"
"                          strcmp(lang, \"c++\") == 0 ? \"cpp\" :\n"
"                          strcmp(lang, \"rust\") == 0 ? \"rs\" : \"go\";\n"
"        char cdir[512];\n"
"        ro_code_cache_dir(cdir, sizeof cdir);\n"
"        char cachebin[640];\n"
"        snprintf(cachebin, sizeof cachebin, \"%s/%016llx.bin\", cdir,\n"
"                 ro_code_hash64(lang, code));\n"
"        char runpath_buf[640];\n"
"        const char *runpath = cachebin;\n"
"        int tmpused = 0;\n"
"        if (access(cachebin, X_OK) != 0) {\n"
"            char path[160];\n"
"            snprintf(path, sizeof path, \"%s.%s\", base, ext);\n"
"            ro_code_write_file(path, code);\n"
"            char tmpbin[704];\n"
"            snprintf(tmpbin, sizeof tmpbin, \"%s.tmp%ld\", cachebin, (long)getpid());\n"
"            if (strcmp(lang, \"rust\") == 0)\n"
"                snprintf(cmd, sizeof cmd, \"export PATH=\\\"$HOME/.cargo/bin:$PATH\\\"; rustc -O -o '%s' '%s'\", tmpbin, path);\n"
"            else if (strcmp(lang, \"c++\") == 0)\n"
"                snprintf(cmd, sizeof cmd, \"c++ -O2 -std=c++17 -o '%s' '%s'\", tmpbin, path);\n"
"            else if (strcmp(lang, \"golang\") == 0)\n"
"                snprintf(cmd, sizeof cmd, \"go build -o '%s' '%s'\", tmpbin, path);\n"
"            else\n"
"                snprintf(cmd, sizeof cmd, \"cc -O2 -o '%s' '%s' -lm\", tmpbin, path);\n"
"            int crc = ro_code_decode((fflush(stdout), system(cmd)));\n"
"            unlink(path);\n"
"            if (crc != 0) {\n"
"                unlink(tmpbin);\n"
"                char buf[256];\n"
"                snprintf(buf, sizeof buf, \"could not compile %s code\", lang);\n"
"                ro_code_die_msg(buf);\n"
"            }\n"
"            if (rename(tmpbin, cachebin) == 0) {\n"
"                runpath = cachebin;\n"
"            } else {\n"
"                snprintf(runpath_buf, sizeof runpath_buf, \"%s\", tmpbin);\n"
"                runpath = runpath_buf;\n"
"                tmpused = 1;\n"
"            }\n"
"        }\n"
"        snprintf(cmd, sizeof cmd, \"'%s'\", runpath);\n"
"        char *run_argv[] = { (char *)runpath, NULL };\n"
"        int rc = ro_code_spawn(runpath, run_argv, cmd);\n"
"        if (tmpused) unlink(runpath);\n"
"        if (rc != 0) {\n"
"            char buf[256];\n"
"            snprintf(buf, sizeof buf, \"%s code exited with %d\", lang, rc);\n"
"            ro_code_die_msg(buf);\n"
"        }\n"
"        return;\n"
"    }\n"
"    if (strcmp(lang, \"c#\") == 0) {\n"
"        char cdir[512];\n"
"        ro_code_cache_dir(cdir, sizeof cdir);\n"
"        char hashdir[640], dll[704];\n"
"        snprintf(hashdir, sizeof hashdir, \"%s/cs_%016llx\", cdir, ro_code_hash64(lang, code));\n"
"        snprintf(dll, sizeof dll, \"%s/code.dll\", hashdir);\n"
"        if (access(dll, F_OK) != 0) {\n"
"            char dir[160], csproj[192], prog[192];\n"
"            snprintf(dir, sizeof dir, \"%s_cs\", base);\n"
"            mkdir(dir, 0777);\n"
"            mkdir(hashdir, 0777);\n"
"            snprintf(csproj, sizeof csproj, \"%s/code.csproj\", dir);\n"
"            snprintf(prog, sizeof prog, \"%s/Program.cs\", dir);\n"
"            ro_code_write_file(csproj,\n"
"                \"<Project Sdk=\\\"Microsoft.NET.Sdk\\\">\\n\"\n"
"                \"  <PropertyGroup>\\n\"\n"
"                \"    <OutputType>Exe</OutputType>\\n\"\n"
"                \"    <TargetFramework>net10.0</TargetFramework>\\n\"\n"
"                \"    <ImplicitUsings>disable</ImplicitUsings>\\n\"\n"
"                \"    <Nullable>disable</Nullable>\\n\"\n"
"                \"  </PropertyGroup>\\n\"\n"
"                \"</Project>\\n\");\n"
"            ro_code_write_file(prog, code);\n"
"            snprintf(cmd, sizeof cmd, \"dotnet build '%s' -c Release -o '%s' >/dev/null 2>&1\", csproj, hashdir);\n"
"            int crc = ro_code_decode((fflush(stdout), system(cmd)));\n"
"            snprintf(cmd, sizeof cmd, \"rm -rf '%s'\", dir);\n"
"            (void)system(cmd);\n"
"            if (crc != 0 || access(dll, F_OK) != 0)\n"
"                ro_code_die_msg(\"could not compile c# code\");\n"
"        }\n"
"        snprintf(cmd, sizeof cmd, \"dotnet '%s'\", dll);\n"
"        char *cs_argv[] = { \"dotnet\", dll, NULL };\n"
"        int rc = ro_code_spawn(\"dotnet\", cs_argv, cmd);\n"
"        if (rc != 0) {\n"
"            char buf[256];\n"
"            snprintf(buf, sizeof buf, \"c# code exited with %d\", rc);\n"
"            ro_code_die_msg(buf);\n"
"        }\n"
"        return;\n"
"    }\n"
"    ro_code_die_msg(\"unsupported code language\");\n"
"}\n"
"/* Web dev mod (SPEC 10.32): bind html + css + javascript into one\n"
" * working page. Mirrors web_combine_page in rolang.c exactly. */\n"
"static const char *ro_web_find_ci(const char *hay, const char *needle) {\n"
"    if (!hay || !needle || !*needle) return NULL;\n"
"    size_t nl = strlen(needle);\n"
"    char first[2] = { needle[0], 0 };\n"
"    char up = (char)toupper((unsigned char)needle[0]);\n"
"    if (up != needle[0]) { first[0] = needle[0]; first[1] = up; }\n"
"    const char *p = hay;\n"
"    while ((p = strpbrk(p, first)) != NULL) {\n"
"        size_t i = 1;\n"
"        while (i < nl && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) i++;\n"
"        if (i == nl) return p;\n"
"        p++;\n"
"    }\n"
"    return NULL;\n"
"}\n"
"static int ro_web_blank(const char *s) {\n"
"    if (!s) return 1;\n"
"    for (; *s; s++) if (!isspace((unsigned char)*s)) return 0;\n"
"    return 1;\n"
"}\n"
"static void ro_web_buf_putn(char **buf, size_t *len, size_t *cap, const char *s, size_t n) {\n"
"    if (*len + n + 1 > *cap) { size_t nc = *cap ? *cap : 64; while (*len + n + 1 > nc) nc *= 2; *buf = xrealloc(*buf, nc); *cap = nc; }\n"
"    memcpy(*buf + *len, s, n); *len += n; (*buf)[*len] = 0;\n"
"}\n"
"static void ro_web_buf_puts(char **buf, size_t *len, size_t *cap, const char *s) { ro_web_buf_putn(buf, len, cap, s, strlen(s)); }\n"
"static void ro_web_buf_putc(char **buf, size_t *len, size_t *cap, char c) { ro_web_buf_putn(buf, len, cap, &c, 1); }\n"
"static char *ro_web_escape_close(const char *s, const char *close_tag) {\n"
"    char *buf = NULL; size_t len = 0, cap = 0;\n"
"    size_t tl = strlen(close_tag);\n"
"    const char *p = s ? s : \"\";\n"
"    while (*p) {\n"
"        const char *lt = strchr(p, '<');\n"
"        if (!lt) { ro_web_buf_puts(&buf, &len, &cap, p); break; }\n"
"        if (lt > p) ro_web_buf_putn(&buf, &len, &cap, p, (size_t)(lt - p));\n"
"        size_t i = 0;\n"
"        while (i < tl && lt[i] && tolower((unsigned char)lt[i]) == tolower((unsigned char)close_tag[i])) i++;\n"
"        if (i == tl) { ro_web_buf_puts(&buf, &len, &cap, \"</\"); ro_web_buf_putc(&buf, &len, &cap, '\\\\'); if (tl > 2) ro_web_buf_putn(&buf, &len, &cap, lt + 2, tl - 2); p = lt + tl; }\n"
"        else { ro_web_buf_putc(&buf, &len, &cap, '<'); p = lt + 1; }\n"
"    }\n"
"    if (!buf) return xstrdup2(\"\");\n"
"    return buf;\n"
"}\n"
"static void ro_web_put_block(char **buf, size_t *len, size_t *cap, const char *open_tag, const char *body, const char *close_tag) {\n"
"    ro_web_buf_puts(buf, len, cap, open_tag);\n"
"    ro_web_buf_putc(buf, len, cap, '\\n');\n"
"    ro_web_buf_puts(buf, len, cap, body);\n"
"    size_t bl = strlen(body);\n"
"    if (bl == 0 || body[bl - 1] != '\\n') ro_web_buf_putc(buf, len, cap, '\\n');\n"
"    ro_web_buf_puts(buf, len, cap, close_tag);\n"
"    ro_web_buf_putc(buf, len, cap, '\\n');\n"
"}\n"
"static char *ro_web_escape_close_borrow(const char *s, const char *close_tag, int *owned) {\n"
"    const char *p = s ? s : \"\";\n"
"    *owned = 0;\n"
"    if (!strstr(p, \"</\")) return (char *)p;   /* no close tag possible: unchanged */\n"
"    *owned = 1;\n"
"    return ro_web_escape_close(p, close_tag);\n"
"}\n"
"static char *ro_web_combine_page(const char *html_in, const char *css_in, const char *js_in) {\n"
"    const char *html = html_in ? html_in : \"\";\n"
"    int css_owned = 0, js_owned = 0;\n"
"    char *css_esc = ro_web_escape_close_borrow(css_in ? css_in : \"\", \"</style\", &css_owned);\n"
"    char *js_esc = ro_web_escape_close_borrow(js_in ? js_in : \"\", \"</script\", &js_owned);\n"
"    int have_css = !ro_web_blank(css_esc);\n"
"    int have_js = !ro_web_blank(js_esc);\n"
"    if (!css_owned && !js_owned && !ro_web_find_ci(html, \"<html\")) {\n"
"        /* Fast path: fragments need no escaping and html is a fragment:\n"
"         * one reserved box, direct memcpy build, no buffer helpers. */\n"
"        size_t hl1 = strlen(html);\n"
"        size_t cl1 = strlen(css_esc), jl1 = strlen(js_esc);\n"
"        size_t need = hl1 + cl1 + jl1 + 256;\n"
"        RoStrHdr *fh = xmalloc(sizeof(RoStrHdr) + need + 1);\n"
"        fh->refcount = 1; fh->cap = (int64_t)need; fh->cplen = -1;\n"
"        char *fp = fh->data;\n"
"        { static const char ro_web_head[] = \"<!DOCTYPE html>\\n<html>\\n<head>\\n<meta charset=\\\"utf-8\\\">\\n\"; memcpy(fp, ro_web_head, sizeof ro_web_head - 1); fp += sizeof ro_web_head - 1; }\n"
"        if (have_css) { memcpy(fp, \"<style>\\n\", 8); fp += 8; memcpy(fp, css_esc, cl1); fp += cl1; if (!cl1 || css_esc[cl1 - 1] != '\\n') *fp++ = '\\n'; memcpy(fp, \"</style>\\n\", 9); fp += 9; }\n"
"        memcpy(fp, \"</head>\\n<body>\\n\", 15); fp += 15;\n"
"        memcpy(fp, html, hl1); fp += hl1;\n"
"        if (hl1 && html[hl1 - 1] != '\\n') *fp++ = '\\n';\n"
"        if (have_js) { memcpy(fp, \"<script>\\n\", 9); fp += 9; memcpy(fp, js_esc, jl1); fp += jl1; if (!jl1 || js_esc[jl1 - 1] != '\\n') *fp++ = '\\n'; memcpy(fp, \"</script>\\n\", 10); fp += 10; }\n"
"        { static const char ro_web_tail[] = \"</body>\\n</html>\\n\"; memcpy(fp, ro_web_tail, sizeof ro_web_tail - 1); fp += sizeof ro_web_tail - 1; }\n"
"        fh->len = (int64_t)(fp - fh->data);\n"
"        *fp = 0;\n"
"        return fh->data;\n"
"    }\n"
"    /* Single reserved boxed output buffer (no growth reallocs, no\n"
"     * final copy): worst-case escape expansion is one byte per\n"
"     * escaped close tag, i.e. <= len/7 per fragment, plus template. */\n"
"    size_t hl0 = strlen(html);\n"
"    size_t cl0 = strlen(css_in ? css_in : \"\"), jl0 = strlen(js_in ? js_in : \"\");\n"
"    size_t reserve = hl0 + cl0 + jl0 + cl0 / 7 + jl0 / 7 + 512;\n"
"    RoStrHdr *oh = xmalloc(sizeof(RoStrHdr) + reserve + 1);\n"
"    oh->refcount = 1; oh->cap = (int64_t)reserve; oh->cplen = -1;\n"
"    char *out = oh->data; size_t len = 0, cap = reserve;\n"
"    if (!ro_web_find_ci(html, \"<html\")) {\n"
"        ro_web_buf_puts(&out, &len, &cap, \"<!DOCTYPE html>\\n<html>\\n<head>\\n<meta charset=\\\"utf-8\\\">\\n\");\n"
"        if (have_css) ro_web_put_block(&out, &len, &cap, \"<style>\", css_esc, \"</style>\");\n"
"        ro_web_buf_puts(&out, &len, &cap, \"</head>\\n<body>\\n\");\n"
"        ro_web_buf_puts(&out, &len, &cap, html);\n"
"        size_t hl = strlen(html);\n"
"        if (hl && html[hl - 1] != '\\n') ro_web_buf_putc(&out, &len, &cap, '\\n');\n"
"        if (have_js) ro_web_put_block(&out, &len, &cap, \"<script>\", js_esc, \"</script>\");\n"
"        ro_web_buf_puts(&out, &len, &cap, \"</body>\\n</html>\\n\");\n"
"    } else {\n"
"        size_t hlen = strlen(html);\n"
"        size_t style_off = 0;\n"
"        const char *head_close = ro_web_find_ci(html, \"</head>\");\n"
"        const char *body_open = ro_web_find_ci(html, \"<body\");\n"
"        if (head_close) style_off = (size_t)(head_close - html);\n"
"        else if (body_open) { const char *gt = strchr(body_open, '>'); style_off = gt ? (size_t)(gt - html) + 1 : hlen; }\n"
"        const char *body_close = ro_web_find_ci(html, \"</body>\");\n"
"        size_t script_off = body_close ? (size_t)(body_close - html) : hlen;\n"
"        struct { size_t off; int is_script; } ins[2];\n"
"        int nins = 0;\n"
"        if (have_css) { ins[nins].off = style_off; ins[nins].is_script = 0; nins++; }\n"
"        if (have_js) { ins[nins].off = script_off; ins[nins].is_script = 1; nins++; }\n"
"        if (nins == 2 && ins[1].off < ins[0].off) { size_t toff = ins[0].off; int tsc = ins[0].is_script; ins[0] = ins[1]; ins[1].off = toff; ins[1].is_script = tsc; }\n"
"        size_t pos = 0;\n"
"        for (int i = 0; i < nins; i++) {\n"
"            if (ins[i].off > pos) { ro_web_buf_putn(&out, &len, &cap, html + pos, ins[i].off - pos); pos = ins[i].off; }\n"
"            if (len > 0 && out[len - 1] != '\\n') ro_web_buf_putc(&out, &len, &cap, '\\n');\n"
"            if (ins[i].is_script) ro_web_put_block(&out, &len, &cap, \"<script>\", js_esc, \"</script>\");\n"
"            else ro_web_put_block(&out, &len, &cap, \"<style>\", css_esc, \"</style>\");\n"
"        }\n"
"        if (pos < hlen) ro_web_buf_putn(&out, &len, &cap, html + pos, hlen - pos);\n"
"    }\n"
"    if (len == 0 || out[len - 1] != '\\n') ro_web_buf_putc(&out, &len, &cap, '\\n');\n"
"    if (css_owned) free(css_esc);\n"
"    if (js_owned) free(js_esc);\n"
"    oh->len = (int64_t)len;\n"
"    out[len] = 0;\n"
"    return out;\n"
"}\n"
"static char *ro_web_build_page(const char *html, const char *css, const char *js) {\n"
"    char *page = ro_web_combine_page(html, css, js);\n"
"    static const char *ro_web_preview_path;\n"
"    static int ro_web_preview_init;\n"
"    if (!ro_web_preview_init) { ro_web_preview_path = getenv(\"ROLANG_WEB_PREVIEW\"); ro_web_preview_init = 1; }\n"
"    const char *path = ro_web_preview_path;\n"
"    if (path && *path) {\n"
"        FILE *f = fopen(path, \"wb\");\n"
"        if (!f) { fprintf(stderr, \"error[file]: could not write web preview file '%s': %s\\n\", path, strerror(errno)); exit(2); }\n"
"        fputs(page, f);\n"
"        fclose(f);\n"
"    }\n"
"    return page;   /* already boxed by ro_web_combine_page */\n"
"}\n"
;

static const char EM_HASHIT_PRELUDE[] =
"/* Hashit (hashit import): OpenSSL EVP via dlopen. Messages and\n"
" * exit codes mirror the interpreter in rolang.c exactly. */\n"
"#include <dlfcn.h>\n"
"typedef struct RoHash {\n"
"    void *ctx;\n"
"    char *algo;\n"
"    int shake;\n"
"    int done;\n"
"    unsigned char digest[64];\n"
"    int dlen;\n"
"    int refcount;\n"
"    char pend[8192];\n"
"    size_t pend_len;\n"
"} RoHash;\n"
"typedef struct RoHashApi {\n"
"    void *handle;\n"
"    void *(*p_ctx_new)(void);\n"
"    int (*p_ctx_free)(void *);\n"
"    const void *(*p_get_md)(const char *);\n"
"    int (*p_init)(void *, const void *, void *);\n"
"    int (*p_update)(void *, const void *, size_t);\n"
"    int (*p_final)(void *, unsigned char *, unsigned int *);\n"
"    int (*p_final_xof)(void *, unsigned char *, size_t);\n"
"    int (*p_copy)(void *, void *);\n"
"    int (*p_pbkdf2)(const char *, int, const unsigned char *, int, int,\n"
"                    const void *, int, unsigned char *);\n"
"    int (*p_scrypt)(const char *, size_t, const unsigned char *, size_t,\n"
"                    uint64_t, uint64_t, uint64_t, uint64_t, unsigned char *, size_t);\n"
"} RoHashApi;\n"
"static RoHashApi ro_hashapi;\n"
"static int ro_hash_tried;\n"
"static pthread_mutex_t ro_hash_lock = PTHREAD_MUTEX_INITIALIZER;\n"
"static _Noreturn void ro_hash_die(const char *kind, const char *msg) {\n"
"    int code = strcmp(kind, \"file\") == 0 ? 2 : 10;\n"
"    fprintf(stderr, \"error[%s]: %s\\n\", kind, msg);\n"
"    exit(code);\n"
"}\n"
"static void ro_hash_load(void) {\n"
"    if (ro_hash_tried) return;\n"
"    pthread_mutex_lock(&ro_hash_lock);\n"
"    if (ro_hash_tried) { pthread_mutex_unlock(&ro_hash_lock); return; }\n"
"    ro_hash_tried = 1;\n"
"    memset(&ro_hashapi, 0, sizeof ro_hashapi);\n"
"    ro_hashapi.handle = dlopen(\"libcrypto.so.3\", RTLD_NOW);\n"
"    if (!ro_hashapi.handle) ro_hashapi.handle = dlopen(\"libcrypto.so\", RTLD_NOW);\n"
"    if (!ro_hashapi.handle) ro_hashapi.handle = dlopen(\"/opt/homebrew/lib/libcrypto.dylib\", RTLD_NOW);\n"
"    if (!ro_hashapi.handle) ro_hashapi.handle = dlopen(\"/usr/local/lib/libcrypto.dylib\", RTLD_NOW);\n"
"    if (!ro_hashapi.handle) ro_hashapi.handle = dlopen(\"libcrypto.dylib\", RTLD_NOW);\n"
"    if (!ro_hashapi.handle)\n"
"        ro_hash_die(\"state\", \"could not load libcrypto\");\n"
"#define RO_HASH_SYM(field, sym) do { \\\n"
"    *(void **)&ro_hashapi.field = dlsym(ro_hashapi.handle, sym); \\\n"
"    if (!ro_hashapi.field) ro_hash_die(\"state\", \"could not load libcrypto\"); \\\n"
"} while (0)\n"
"    RO_HASH_SYM(p_ctx_new, \"EVP_MD_CTX_new\");\n"
"    RO_HASH_SYM(p_ctx_free, \"EVP_MD_CTX_free\");\n"
"    RO_HASH_SYM(p_get_md, \"EVP_get_digestbyname\");\n"
"    RO_HASH_SYM(p_init, \"EVP_DigestInit_ex\");\n"
"    RO_HASH_SYM(p_update, \"EVP_DigestUpdate\");\n"
"    RO_HASH_SYM(p_final, \"EVP_DigestFinal_ex\");\n"
"    RO_HASH_SYM(p_final_xof, \"EVP_DigestFinalXOF\");\n"
"    RO_HASH_SYM(p_copy, \"EVP_MD_CTX_copy_ex\");\n"
"    RO_HASH_SYM(p_pbkdf2, \"PKCS5_PBKDF2_HMAC\");\n"
"    RO_HASH_SYM(p_scrypt, \"EVP_PBE_scrypt\");\n"
"#undef RO_HASH_SYM\n"
"    pthread_mutex_unlock(&ro_hash_lock);\n"
"}\n"
"static const char *ro_hash_ossl_name(const char *algo, int *shake_out) {\n"
"    *shake_out = 0;\n"
"    if (strcmp(algo, \"md5\") == 0) return \"MD5\";\n"
"    if (strcmp(algo, \"sha1\") == 0) return \"SHA1\";\n"
"    if (strcmp(algo, \"sha224\") == 0) return \"SHA224\";\n"
"    if (strcmp(algo, \"sha256\") == 0) return \"SHA256\";\n"
"    if (strcmp(algo, \"sha384\") == 0) return \"SHA384\";\n"
"    if (strcmp(algo, \"sha512\") == 0) return \"SHA512\";\n"
"    if (strcmp(algo, \"sha3-224\") == 0) return \"SHA3-224\";\n"
"    if (strcmp(algo, \"sha3-256\") == 0) return \"SHA3-256\";\n"
"    if (strcmp(algo, \"sha3-384\") == 0) return \"SHA3-384\";\n"
"    if (strcmp(algo, \"sha3-512\") == 0) return \"SHA3-512\";\n"
"    if (strcmp(algo, \"blake2b\") == 0) return \"BLAKE2B512\";\n"
"    if (strcmp(algo, \"blake2s\") == 0) return \"BLAKE2S256\";\n"
"    if (strcmp(algo, \"shake128\") == 0) { *shake_out = 1; return \"SHAKE128\"; }\n"
"    if (strcmp(algo, \"shake256\") == 0) { *shake_out = 1; return \"SHAKE256\"; }\n"
"    return NULL;\n"
"}\n"
"static char *ro_hash_lower(const char *s) {\n"
"    char *out = xstrdup2(s ? s : \"\");\n"
"    for (char *p = out; *p; p++) *p = (char)tolower((unsigned char)*p);\n"
"    return out;\n"
"}\n"
"static RoHash *ro_hash_new(const char *algo_user) {\n"
"    ro_hash_load();\n"
"    char *algo = ro_hash_lower(algo_user);\n"
"    int shake = 0;\n"
"    const char *ossl = ro_hash_ossl_name(algo, &shake);\n"
"    if (!ossl) {\n"
"        char buf[640];\n"
"        snprintf(buf, sizeof buf, \"unknown hash algorithm \\\"%s\\\" (use md5, sha1, sha224, sha256, sha384, sha512, sha3-224, sha3-256, sha3-384, sha3-512, blake2b, blake2s, shake128 or shake256)\", algo);\n"
"        free(algo);\n"
"        ro_hash_die(\"state\", buf);\n"
"    }\n"
"    RoHash *hb = xmalloc(sizeof(RoHash));\n"
"    memset(hb, 0, sizeof *hb);\n"
"    hb->refcount = 1;\n"
"    hb->algo = algo;\n"
"    hb->shake = shake;\n"
"    hb->ctx = ro_hashapi.p_ctx_new();\n"
"    const void *md = ro_hashapi.p_get_md(ossl);\n"
"    if (!hb->ctx || !md || ro_hashapi.p_init(hb->ctx, md, NULL) != 1) {\n"
"        free(algo);\n"
"        free(hb);\n"
"        ro_hash_die(\"state\", \"could not start the hash\");\n"
"    }\n"
"    return hb;\n"
"}\n"
"static void ro_hash_release(RoHash *hb) {\n"
"    if (!hb) return;\n"
"    if (--hb->refcount > 0) return;\n"
"    if (hb->ctx) ro_hashapi.p_ctx_free(hb->ctx);\n"
"    free(hb->algo);\n"
"    free(hb);\n"
"}\n"
"static void ro_hash_finish(RoHash *hb) {\n"
"    if (hb->done) return;\n"
"    if (hb->pend_len) { if (ro_hashapi.p_update(hb->ctx, hb->pend, hb->pend_len) != 1) ro_hash_die(\"state\", \"could not update the hash\"); hb->pend_len = 0; }\n"
"    if (hb->shake) {\n"
"        if (ro_hashapi.p_final_xof(hb->ctx, hb->digest, 32) != 1)\n"
"            ro_hash_die(\"state\", \"could not finish the hash\");\n"
"        hb->dlen = 32;\n"
"    } else {\n"
"        unsigned int len = 0;\n"
"        if (ro_hashapi.p_final(hb->ctx, hb->digest, &len) != 1)\n"
"            ro_hash_die(\"state\", \"could not finish the hash\");\n"
"        hb->dlen = (int)len;\n"
"    }\n"
"    hb->done = 1;\n"
"}\n"
"static void ro_hash_update(RoHash *hb, const char *data, size_t len) {\n"
"    if (hb->done)\n"
"        ro_hash_die(\"state\", \"hash is already finished (start a new hash to add more)\");\n"
"    /* Buffer small adds and flush in 8KB runs: per-call EVP dispatch\n"
"     * dominated the incremental-hash idiom (add-to in a loop). */\n"
"    while (len > 0) {\n"
"        size_t room = sizeof hb->pend - hb->pend_len;\n"
"        if (len >= room) {\n"
"            if (hb->pend_len) { if (ro_hashapi.p_update(hb->ctx, hb->pend, hb->pend_len) != 1) ro_hash_die(\"state\", \"could not update the hash\"); hb->pend_len = 0; }\n"
"            if (len >= sizeof hb->pend) { if (ro_hashapi.p_update(hb->ctx, data, len) != 1) ro_hash_die(\"state\", \"could not update the hash\"); return; }\n"
"        }\n"
"        size_t take = len < room ? len : room;\n"
"        memcpy(hb->pend + hb->pend_len, data, take);\n"
"        hb->pend_len += take;\n"
"        data += take; len -= take;\n"
"    }\n"
"}\n"
"static char *ro_hash_hex(RoHash *hb) {\n"
"    ro_hash_finish(hb);\n"
"    static const char hexd[] = \"0123456789abcdef\";\n"
"    char *out = xmalloc((size_t)hb->dlen * 2 + 1);\n"
"    for (int i = 0; i < hb->dlen; i++) {\n"
"        out[i * 2] = hexd[hb->digest[i] >> 4];\n"
"        out[i * 2 + 1] = hexd[hb->digest[i] & 15];\n"
"    }\n"
"    out[hb->dlen * 2] = 0;\n"
"    return ro_str_box_take(out);\n"
"}\n"
"static unsigned char *ro_hash_digest(RoHash *hb, int64_t *out_n) {\n"
"    ro_hash_finish(hb);\n"
"    unsigned char *out = xmalloc((size_t)(hb->dlen > 0 ? hb->dlen : 1));\n"
"    memcpy(out, hb->digest, (size_t)hb->dlen);\n"
"    *out_n = hb->dlen;\n"
"    return out;\n"
"}\n"
"static RoHash *ro_hash_copy(RoHash *src) {\n"
"    ro_hash_load();\n"
"    RoHash *hb = xmalloc(sizeof(RoHash));\n"
"    memset(hb, 0, sizeof *hb);\n"
"    hb->refcount = 1;\n"
"    hb->algo = xstrdup2(src->algo);\n"
"    hb->shake = src->shake;\n"
"    if (src->done) {\n"
"        hb->done = 1;\n"
"        hb->dlen = src->dlen;\n"
"        memcpy(hb->digest, src->digest, sizeof hb->digest);\n"
"        hb->ctx = ro_hashapi.p_ctx_new();\n"
"        const void *md = ro_hashapi.p_get_md(ro_hash_ossl_name(src->algo, &hb->shake));\n"
"        if (hb->ctx && md) (void)ro_hashapi.p_init(hb->ctx, md, NULL);\n"
"        return hb;\n"
"    }\n"
"    hb->ctx = ro_hashapi.p_ctx_new();\n"
"    if (!hb->ctx || ro_hashapi.p_copy(hb->ctx, src->ctx) != 1) {\n"
"        free(hb->algo);\n"
"        free(hb);\n"
"        ro_hash_die(\"state\", \"could not copy the hash\");\n"
"    }\n"
"    memcpy(hb->pend, src->pend, src->pend_len);\n"
"    hb->pend_len = src->pend_len;\n"
"    return hb;\n"
"}\n"
"static char *ro_hash_oneshot(const char *algo, const char *text) {\n"
"    RoHash *hb = ro_hash_new(algo);\n"
"    ro_hash_update(hb, text ? text : \"\", strlen(text ? text : \"\"));\n"
"    char *hex = ro_hash_hex(hb);\n"
"    ro_hash_release(hb);\n"
"    return hex;\n"
"}\n"
"static char *ro_hash_file(const char *algo, const char *path) {\n"
"    FILE *f = fopen(path, \"rb\");\n"
"    if (!f) {\n"
"        char buf[640];\n"
"        snprintf(buf, sizeof buf, \"could not read file \\\"%s\\\": %s\", path, strerror(errno));\n"
"        ro_hash_die(\"file\", buf);\n"
"    }\n"
"    RoHash *hb = ro_hash_new(algo);\n"
"    char buf2[8192];\n"
"    size_t n;\n"
"    while ((n = fread(buf2, 1, sizeof buf2, f)) > 0)\n"
"        ro_hash_update(hb, buf2, n);\n"
"    fclose(f);\n"
"    char *hex = ro_hash_hex(hb);\n"
"    ro_hash_release(hb);\n"
"    return hex;\n"
"}\n"
"static char *ro_hash_derive_hex(const unsigned char *key, int klen) {\n"
"    static const char hexd[] = \"0123456789abcdef\";\n"
"    char *out = xmalloc((size_t)klen * 2 + 1);\n"
"    for (int i = 0; i < klen; i++) {\n"
"        out[i * 2] = hexd[key[i] >> 4];\n"
"        out[i * 2 + 1] = hexd[key[i] & 15];\n"
"    }\n"
"    out[klen * 2] = 0;\n"
"    return ro_str_box_take(out);\n"
"}\n"
"static char *ro_hash_pbkdf2(const char *pw, const char *salt, int64_t rounds) {\n"
"    ro_hash_load();\n"
"    if (rounds <= 0) {\n"
"        char buf[256];\n"
"        snprintf(buf, sizeof buf, \"derive rounds must be positive (got %lld)\", (long long)rounds);\n"
"        ro_hash_die(\"state\", buf);\n"
"    }\n"
"    unsigned char key[32];\n"
"    const void *md = ro_hashapi.p_get_md(\"SHA256\");\n"
"    if (!md || ro_hashapi.p_pbkdf2(pw ? pw : \"\", (int)strlen(pw ? pw : \"\"),\n"
"                                   (const unsigned char *)(salt ? salt : \"\"),\n"
"                                   (int)strlen(salt ? salt : \"\"),\n"
"                                   (int)rounds, md, 32, key) != 1)\n"
"        ro_hash_die(\"state\", \"could not derive the key\");\n"
"    return ro_hash_derive_hex(key, 32);\n"
"}\n"
"static char *ro_hash_scrypt(const char *pw, const char *salt) {\n"
"    ro_hash_load();\n"
"    unsigned char key[32];\n"
"    if (ro_hashapi.p_scrypt(pw ? pw : \"\", strlen(pw ? pw : \"\"),\n"
"                            (const unsigned char *)(salt ? salt : \"\"), strlen(salt ? salt : \"\"),\n"
"                            16384, 8, 1, (uint64_t)1 << 30, key, sizeof key) != 1)\n"
"        ro_hash_die(\"state\", \"could not derive the key\");\n"
"    return ro_hash_derive_hex(key, 32);\n"
"}\n"
"static void ro_fmt_hasher(StrBuf *sb, const void *p) {\n"
"    const RoHash *hb = (const RoHash *)p;\n"
"    sb_puts(sb, \"<hash \");\n"
"    sb_puts(sb, hb && hb->algo ? hb->algo : \"?\");\n"
"    sb_putc(sb, '>');\n"
"}\n"
"static RoVal ro_box_hasher(RoHash *hb) {\n"
"    RoVal v;\n"
"    v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"hasher\";\n"
"    v.ptr = hb; v.fmt = ro_fmt_hasher;\n"
"    return v;\n"
"}\n"
;

static const char EM_JSON_PRELUDE[] =
"/* JSON (json import): parsed trees, serialization, dynamic\n"
" * conversions. Messages/codes mirror the interpreter in rolang.c. */\n"
"typedef struct RoJson RoJson;\n"
"struct RoJson {\n"
"    int kind;                   /* 0 null, 1 bool, 2 int, 3 float, 4 string, 5 array, 6 object */\n"
"    int64_t i;\n"
"    double f;\n"
"    int b;\n"
"    int unsig;\n"
"    char *s;\n"
"    RoJson **items;\n"
"    char **keys;\n"
"    int count, cap;\n"
"    int refcount;\n"
"};\n"
"static _Noreturn void ro_json_die(const char *kind, const char *msg) {\n"
"    int code = strcmp(kind, \"file\") == 0 ? 2 :\n"
"               strcmp(kind, \"type\") == 0 ? 4 :\n"
"               strcmp(kind, \"range\") == 0 ? 5 :\n"
"               strcmp(kind, \"parse\") == 0 ? 6 : 10;\n"
"    fprintf(stderr, \"error[%s]: %s\\n\", kind, msg);\n"
"    exit(code);\n"
"}\n"
"static RoJson *ro_json_new(int kind) {\n"
"    RoJson *j = xmalloc(sizeof(RoJson));\n"
"    memset(j, 0, sizeof *j);\n"
"    j->kind = kind;\n"
"    j->refcount = 1;\n"
"    return j;\n"
"}\n"
"static void ro_json_release(RoJson *j) {\n"
"    if (!j) return;\n"
"    if (--j->refcount > 0) return;\n"
"    free(j->s);\n"
"    for (int i = 0; i < j->count; i++) {\n"
"        ro_json_release(j->items[i]);\n"
"        if (j->keys) free(j->keys[i]);\n"
"    }\n"
"    free(j->items);\n"
"    free(j->keys);\n"
"    free(j);\n"
"}\n"
"static RoJson *ro_json_clone_ref(RoJson *j) {\n"
"    if (j) j->refcount++;\n"
"    return j ? j : ro_json_new(0);\n"
"}\n"
"static const char *ro_json_kind_name(int kind) {\n"
"    switch (kind) {\n"
"        case 0: return \"null\";\n"
"        case 1: return \"boolean\";\n"
"        case 2: return \"integer\";\n"
"        case 3: return \"float\";\n"
"        case 4: return \"string\";\n"
"        case 5: return \"array\";\n"
"        default: return \"object\";\n"
"    }\n"
"}\n"
"static int ro_json_truthy(const RoJson *j) {\n"
"    if (!j) return 0;\n"
"    switch (j->kind) {\n"
"        case 0: return 0;\n"
"        case 1: return j->b;\n"
"        case 2: return j->i != 0;\n"
"        case 3: return j->f != 0.0;\n"
"        case 4: return j->s && j->s[0] != '\\0';\n"
"        default: return j->count > 0;\n"
"    }\n"
"}\n"
"static int ro_json_equal(const RoJson *a, const RoJson *b) {\n"
"    if (!a || !b) return a == b;\n"
"    if ((a->kind == 2 || a->kind == 3) && (b->kind == 2 || b->kind == 3)) {\n"
"        if (a->kind == 3 || b->kind == 3) {\n"
"            double x = a->kind == 3 ? a->f : (a->unsig ? (double)(uint64_t)a->i : (double)a->i);\n"
"            double y = b->kind == 3 ? b->f : (b->unsig ? (double)(uint64_t)b->i : (double)b->i);\n"
"            return x == y;\n"
"        }\n"
"        if (a->unsig || b->unsig) return (uint64_t)a->i == (uint64_t)b->i;\n"
"        return a->i == b->i;\n"
"    }\n"
"    if (a->kind != b->kind) return 0;\n"
"    switch (a->kind) {\n"
"        case 0: return 1;\n"
"        case 1: return a->b == b->b;\n"
"        case 4: return strcmp(a->s ? a->s : \"\", b->s ? b->s : \"\") == 0;\n"
"        case 5:\n"
"            if (a->count != b->count) return 0;\n"
"            for (int i = 0; i < a->count; i++)\n"
"                if (!ro_json_equal(a->items[i], b->items[i])) return 0;\n"
"            return 1;\n"
"        default: {\n"
"            if (a->count != b->count) return 0;\n"
"            for (int i = 0; i < a->count; i++) {\n"
"                int found = 0;\n"
"                for (int k = 0; k < b->count; k++) {\n"
"                    if (strcmp(a->keys[i], b->keys[k]) == 0) {\n"
"                        found = ro_json_equal(a->items[i], b->items[k]);\n"
"                        break;\n"
"                    }\n"
"                }\n"
"                if (!found) return 0;\n"
"            }\n"
"            return 1;\n"
"        }\n"
"    }\n"
"}\n"
"static int ro_json_cmp(RoJson *a, RoJson *b) {\n"
"    int ca = (a && (a->kind == 2 || a->kind == 3)) ? 2 : (a ? a->kind : 0);\n"
"    int cb = (b && (b->kind == 2 || b->kind == 3)) ? 2 : (b ? b->kind : 0);\n"
"    char buf[160];\n"
"    if (ca != cb) {\n"
"        snprintf(buf, sizeof buf, \"cannot compare json %s and json %s\",\n"
"                 ro_json_kind_name(a ? a->kind : 0), ro_json_kind_name(b ? b->kind : 0));\n"
"        ro_json_die(\"type\", buf);\n"
"    }\n"
"    if (ca == 2) {\n"
"        if (a->kind == 3 || b->kind == 3) {\n"
"            double x = a->kind == 3 ? a->f : (a->unsig ? (double)(uint64_t)a->i : (double)a->i);\n"
"            double y = b->kind == 3 ? b->f : (b->unsig ? (double)(uint64_t)b->i : (double)b->i);\n"
"            return x < y ? -1 : x > y ? 1 : 0;\n"
"        }\n"
"        if (a->unsig || b->unsig) {\n"
"            uint64_t x = (uint64_t)a->i, y = (uint64_t)b->i;\n"
"            return x < y ? -1 : x > y ? 1 : 0;\n"
"        }\n"
"        return a->i < b->i ? -1 : a->i > b->i ? 1 : 0;\n"
"    }\n"
"    if (ca == 0) return 0;\n"
"    if (ca == 1) return a->b < b->b ? -1 : a->b > b->b ? 1 : 0;\n"
"    if (ca == 4) {\n"
"        int c = strcmp(a->s ? a->s : \"\", b->s ? b->s : \"\");\n"
"        return c < 0 ? -1 : c > 0 ? 1 : 0;\n"
"    }\n"
"    snprintf(buf, sizeof buf, \"cannot compare json %s and json %s\",\n"
"             ro_json_kind_name(a->kind), ro_json_kind_name(b->kind));\n"
"    ro_json_die(\"type\", buf);\n"
"}\n"
"static void ro_json_escape_into(StrBuf *sb, const char *s) {\n"
"    sb_putc(sb, '\"');\n"
"    for (const unsigned char *p = (const unsigned char *)(s ? s : \"\"); *p; p++) {\n"
"        unsigned char c = *p;\n"
"        switch (c) {\n"
"            case '\"': sb_puts(sb, \"\\\\\\\"\"); break;\n"
"            case '\\\\': sb_puts(sb, \"\\\\\\\\\"); break;\n"
"            case '\\b': sb_puts(sb, \"\\\\b\"); break;\n"
"            case '\\f': sb_puts(sb, \"\\\\f\"); break;\n"
"            case '\\n': sb_puts(sb, \"\\\\n\"); break;\n"
"            case '\\r': sb_puts(sb, \"\\\\r\"); break;\n"
"            case '\\t': sb_puts(sb, \"\\\\t\"); break;\n"
"            default:\n"
"                if (c < 0x20) {\n"
"                    char buf[8];\n"
"                    snprintf(buf, sizeof buf, \"\\\\u%04x\", c);\n"
"                    sb_puts(sb, buf);\n"
"                } else sb_putc(sb, (char)c);\n"
"                break;\n"
"        }\n"
"    }\n"
"    sb_putc(sb, '\"');\n"
"}\n"
"static void ro_json_format_double(char *buf, size_t n, double v) {\n"
"    if (isnan(v) || isinf(v)) {\n"
"        snprintf(buf, n, \"null\");\n"
"        return;\n"
"    }\n"
"    snprintf(buf, n, \"%.15g\", v);\n"
"    if (!strchr(buf, '.') && !strchr(buf, 'e') && !strchr(buf, 'E'))\n"
"        strncat(buf, \".0\", n - strlen(buf) - 1);\n"
"}\n"
"static void ro_json_serialize_into(StrBuf *sb, RoJson *j, int pretty, int indent) {\n"
"    char buf[64];\n"
"    if (!j) { sb_puts(sb, \"null\"); return; }\n"
"    switch (j->kind) {\n"
"        case 0: sb_puts(sb, \"null\"); return;\n"
"        case 1: sb_puts(sb, j->b ? \"true\" : \"false\"); return;\n"
"        case 2:\n"
"            if (j->unsig) snprintf(buf, sizeof buf, \"%llu\", (unsigned long long)(uint64_t)j->i);\n"
"            else snprintf(buf, sizeof buf, \"%lld\", (long long)j->i);\n"
"            sb_puts(sb, buf);\n"
"            return;\n"
"        case 3:\n"
"            ro_json_format_double(buf, sizeof buf, j->f);\n"
"            sb_puts(sb, buf);\n"
"            return;\n"
"        case 4: ro_json_escape_into(sb, j->s); return;\n"
"        case 5:\n"
"            if (j->count == 0) { sb_puts(sb, \"[]\"); return; }\n"
"            sb_putc(sb, '[');\n"
"            for (int i = 0; i < j->count; i++) {\n"
"                if (i) sb_putc(sb, ',');\n"
"                if (pretty) {\n"
"                    sb_putc(sb, '\\n');\n"
"                    for (int k = 0; k < indent + 2; k++) sb_putc(sb, ' ');\n"
"                }\n"
"                ro_json_serialize_into(sb, j->items[i], pretty, indent + 2);\n"
"            }\n"
"            if (pretty) {\n"
"                sb_putc(sb, '\\n');\n"
"                for (int k = 0; k < indent; k++) sb_putc(sb, ' ');\n"
"            }\n"
"            sb_putc(sb, ']');\n"
"            return;\n"
"        default:\n"
"            if (j->count == 0) { sb_puts(sb, \"{}\"); return; }\n"
"            sb_putc(sb, '{');\n"
"            for (int i = 0; i < j->count; i++) {\n"
"                if (i) sb_putc(sb, ',');\n"
"                if (pretty) {\n"
"                    sb_putc(sb, '\\n');\n"
"                    for (int k = 0; k < indent + 2; k++) sb_putc(sb, ' ');\n"
"                }\n"
"                ro_json_escape_into(sb, j->keys[i]);\n"
"                sb_puts(sb, pretty ? \": \" : \":\");\n"
"                ro_json_serialize_into(sb, j->items[i], pretty, indent + 2);\n"
"            }\n"
"            if (pretty) {\n"
"                sb_putc(sb, '\\n');\n"
"                for (int k = 0; k < indent; k++) sb_putc(sb, ' ');\n"
"            }\n"
"            sb_putc(sb, '}');\n"
"            return;\n"
"    }\n"
"}\n"
"static char *ro_json_serialize(RoJson *j, int pretty) {\n"
"    StrBuf sb = {0};\n"
"    ro_json_serialize_into(&sb, j, pretty, 0);\n"
"    return sb.buf ? sb.buf : xstrdup2(\"null\");\n"
"}\n"
"typedef struct {\n"
"    const char *s;\n"
"    size_t pos, len;\n"
"} RoJsonParse;\n"
"static _Noreturn void ro_json_parse_die(RoJsonParse *p, const char *detail) {\n"
"    fprintf(stderr, \"error[parse]: invalid JSON at position %zu: %s\\n\", p->pos, detail);\n"
"    exit(6);\n"
"}\n"
"static void ro_json_skip_ws(RoJsonParse *p) {\n"
"    while (p->pos < p->len) {\n"
"        char c = p->s[p->pos];\n"
"        if (c == ' ' || c == '\\t' || c == '\\n' || c == '\\r') p->pos++;\n"
"        else break;\n"
"    }\n"
"}\n"
"static void ro_json_utf8_put(StrBuf *sb, int64_t cp) {\n"
"    if (cp < 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;\n"
"    if (cp < 0x80) sb_putc(sb, (char)cp);\n"
"    else if (cp < 0x800) {\n"
"        sb_putc(sb, (char)(0xC0 | (cp >> 6)));\n"
"        sb_putc(sb, (char)(0x80 | (cp & 0x3F)));\n"
"    } else if (cp < 0x10000) {\n"
"        sb_putc(sb, (char)(0xE0 | (cp >> 12)));\n"
"        sb_putc(sb, (char)(0x80 | ((cp >> 6) & 0x3F)));\n"
"        sb_putc(sb, (char)(0x80 | (cp & 0x3F)));\n"
"    } else {\n"
"        sb_putc(sb, (char)(0xF0 | (cp >> 18)));\n"
"        sb_putc(sb, (char)(0x80 | ((cp >> 12) & 0x3F)));\n"
"        sb_putc(sb, (char)(0x80 | ((cp >> 6) & 0x3F)));\n"
"        sb_putc(sb, (char)(0x80 | (cp & 0x3F)));\n"
"    }\n"
"}\n"
"static int ro_json_hex4(RoJsonParse *p) {\n"
"    if (p->pos + 4 > p->len) ro_json_parse_die(p, \"bad \\\\u escape\");\n"
"    int v = 0;\n"
"    for (int i = 0; i < 4; i++) {\n"
"        char c = p->s[p->pos++];\n"
"        v <<= 4;\n"
"        if (c >= '0' && c <= '9') v += c - '0';\n"
"        else if (c >= 'a' && c <= 'f') v += c - 'a' + 10;\n"
"        else if (c >= 'A' && c <= 'F') v += c - 'A' + 10;\n"
"        else ro_json_parse_die(p, \"bad \\\\u escape\");\n"
"    }\n"
"    return v;\n"
"}\n"
"static char *ro_json_parse_string_raw(RoJsonParse *p) {\n"
"    p->pos++;\n"
"    StrBuf sb = {0};\n"
"    for (;;) {\n"
"        if (p->pos >= p->len) ro_json_parse_die(p, \"unterminated string\");\n"
"        unsigned char c = (unsigned char)p->s[p->pos++];\n"
"        if (c == '\"') break;\n"
"        if (c < 0x20) ro_json_parse_die(p, \"control character in string\");\n"
"        if (c == '\\\\') {\n"
"            if (p->pos >= p->len) ro_json_parse_die(p, \"unterminated escape\");\n"
"            char e = p->s[p->pos++];\n"
"            switch (e) {\n"
"                case '\"': sb_putc(&sb, '\"'); break;\n"
"                case '\\\\': sb_putc(&sb, '\\\\'); break;\n"
"                case '/': sb_putc(&sb, '/'); break;\n"
"                case 'b': sb_putc(&sb, '\\b'); break;\n"
"                case 'f': sb_putc(&sb, '\\f'); break;\n"
"                case 'n': sb_putc(&sb, '\\n'); break;\n"
"                case 'r': sb_putc(&sb, '\\r'); break;\n"
"                case 't': sb_putc(&sb, '\\t'); break;\n"
"                case 'u': {\n"
"                    int cp = ro_json_hex4(p);\n"
"                    if (cp >= 0xD800 && cp <= 0xDBFF) {\n"
"                        if (p->pos + 1 < p->len && p->s[p->pos] == '\\\\' && p->s[p->pos + 1] == 'u') {\n"
"                            p->pos += 2;\n"
"                            int lo = ro_json_hex4(p);\n"
"                            if (lo < 0xDC00 || lo > 0xDFFF)\n"
"                                ro_json_parse_die(p, \"bad surrogate pair in string\");\n"
"                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);\n"
"                        } else ro_json_parse_die(p, \"lone surrogate in string\");\n"
"                    } else if (cp >= 0xDC00 && cp <= 0xDFFF)\n"
"                        ro_json_parse_die(p, \"lone surrogate in string\");\n"
"                    ro_json_utf8_put(&sb, cp);\n"
"                    break;\n"
"                }\n"
"                default: ro_json_parse_die(p, \"bad escape in string\");\n"
"            }\n"
"        } else {\n"
"            sb_putc(&sb, (char)c);\n"
"        }\n"
"    }\n"
"    return sb.buf ? sb.buf : xstrdup2(\"\");\n"
"}\n"
"static RoJson *ro_json_parse_value(RoJsonParse *p, int depth);\n"
"static void ro_json_obj_put(RoJson *o, const char *key, RoJson *child) {\n"
"    char *k = xstrdup2(key ? key : \"\");\n"
"    for (int i = 0; i < o->count; i++) {\n"
"        if (strcmp(o->keys[i], k) == 0) {\n"
"            ro_json_release(o->items[i]);\n"
"            o->items[i] = child;\n"
"            free(k);\n"
"            return;\n"
"        }\n"
"    }\n"
"    if (o->count >= o->cap) {\n"
"        o->cap = o->cap ? o->cap * 2 : 8;\n"
"        o->items = xrealloc(o->items, (size_t)o->cap * sizeof(RoJson *));\n"
"        o->keys = xrealloc(o->keys, (size_t)o->cap * sizeof(char *));\n"
"    }\n"
"    o->keys[o->count] = k;\n"
"    o->items[o->count] = child;\n"
"    o->count++;\n"
"}\n"
"static void ro_json_arr_push(RoJson *a, RoJson *child) {\n"
"    if (a->count >= a->cap) {\n"
"        a->cap = a->cap ? a->cap * 2 : 8;\n"
"        a->items = xrealloc(a->items, (size_t)a->cap * sizeof(RoJson *));\n"
"    }\n"
"    a->items[a->count++] = child;\n"
"}\n"
"static RoJson *ro_json_parse_value(RoJsonParse *p, int depth) {\n"
"    if (depth > 512) ro_json_parse_die(p, \"JSON is nested too deeply\");\n"
"    ro_json_skip_ws(p);\n"
"    if (p->pos >= p->len) ro_json_parse_die(p, \"unexpected end of input\");\n"
"    char c = p->s[p->pos];\n"
"    if (c == '{') {\n"
"        p->pos++;\n"
"        RoJson *o = ro_json_new(6);\n"
"        ro_json_skip_ws(p);\n"
"        if (p->pos < p->len && p->s[p->pos] == '}') { p->pos++; return o; }\n"
"        for (;;) {\n"
"            ro_json_skip_ws(p);\n"
"            if (p->pos >= p->len || p->s[p->pos] != '\"')\n"
"                ro_json_parse_die(p, \"expected a string key in object\");\n"
"            char *key = ro_json_parse_string_raw(p);\n"
"            ro_json_skip_ws(p);\n"
"            if (p->pos >= p->len || p->s[p->pos] != ':')\n"
"                ro_json_parse_die(p, \"expected ':' after object key\");\n"
"            p->pos++;\n"
"            RoJson *child = ro_json_parse_value(p, depth + 1);\n"
"            ro_json_obj_put(o, key, child);\n"
"            free(key);\n"
"            ro_json_skip_ws(p);\n"
"            if (p->pos < p->len && p->s[p->pos] == ',') { p->pos++; continue; }\n"
"            if (p->pos < p->len && p->s[p->pos] == '}') { p->pos++; break; }\n"
"            ro_json_parse_die(p, \"expected ',' or '}' in object\");\n"
"        }\n"
"        return o;\n"
"    }\n"
"    if (c == '[') {\n"
"        p->pos++;\n"
"        RoJson *a = ro_json_new(5);\n"
"        ro_json_skip_ws(p);\n"
"        if (p->pos < p->len && p->s[p->pos] == ']') { p->pos++; return a; }\n"
"        for (;;) {\n"
"            RoJson *child = ro_json_parse_value(p, depth + 1);\n"
"            ro_json_arr_push(a, child);\n"
"            ro_json_skip_ws(p);\n"
"            if (p->pos < p->len && p->s[p->pos] == ',') { p->pos++; continue; }\n"
"            if (p->pos < p->len && p->s[p->pos] == ']') { p->pos++; break; }\n"
"            ro_json_parse_die(p, \"expected ',' or ']' in array\");\n"
"        }\n"
"        return a;\n"
"    }\n"
"    if (c == '\"') {\n"
"        RoJson *j = ro_json_new(4);\n"
"        j->s = ro_json_parse_string_raw(p);\n"
"        return j;\n"
"    }\n"
"    if (p->pos + 4 <= p->len && strncmp(p->s + p->pos, \"true\", 4) == 0) {\n"
"        p->pos += 4;\n"
"        RoJson *j = ro_json_new(1);\n"
"        j->b = 1;\n"
"        return j;\n"
"    }\n"
"    if (p->pos + 5 <= p->len && strncmp(p->s + p->pos, \"false\", 5) == 0) {\n"
"        p->pos += 5;\n"
"        return ro_json_new(1);\n"
"    }\n"
"    if (p->pos + 4 <= p->len && strncmp(p->s + p->pos, \"null\", 4) == 0) {\n"
"        p->pos += 4;\n"
"        return ro_json_new(0);\n"
"    }\n"
"    {\n"
"        size_t start = p->pos;\n"
"        int is_float = 0;\n"
"        if (p->pos < p->len && p->s[p->pos] == '-') p->pos++;\n"
"        if (p->pos >= p->len || p->s[p->pos] < '0' || p->s[p->pos] > '9')\n"
"            ro_json_parse_die(p, \"expected a JSON value\");\n"
"        if (p->s[p->pos] == '0') {\n"
"            p->pos++;\n"
"            if (p->pos < p->len && p->s[p->pos] >= '0' && p->s[p->pos] <= '9')\n"
"                ro_json_parse_die(p, \"leading zeroes are not allowed in numbers\");\n"
"        } else {\n"
"            while (p->pos < p->len && p->s[p->pos] >= '0' && p->s[p->pos] <= '9') p->pos++;\n"
"        }\n"
"        if (p->pos < p->len && p->s[p->pos] == '.') {\n"
"            is_float = 1;\n"
"            p->pos++;\n"
"            if (p->pos >= p->len || p->s[p->pos] < '0' || p->s[p->pos] > '9')\n"
"                ro_json_parse_die(p, \"expected digits after '.' in number\");\n"
"            while (p->pos < p->len && p->s[p->pos] >= '0' && p->s[p->pos] <= '9') p->pos++;\n"
"        }\n"
"        if (p->pos < p->len && (p->s[p->pos] == 'e' || p->s[p->pos] == 'E')) {\n"
"            is_float = 1;\n"
"            p->pos++;\n"
"            if (p->pos < p->len && (p->s[p->pos] == '+' || p->s[p->pos] == '-')) p->pos++;\n"
"            if (p->pos >= p->len || p->s[p->pos] < '0' || p->s[p->pos] > '9')\n"
"                ro_json_parse_die(p, \"expected digits in number exponent\");\n"
"            while (p->pos < p->len && p->s[p->pos] >= '0' && p->s[p->pos] <= '9') p->pos++;\n"
"        }\n"
"        char numbuf[64];\n"
"        size_t nlen = p->pos - start;\n"
"        if (nlen >= sizeof numbuf) ro_json_parse_die(p, \"number is too long\");\n"
"        memcpy(numbuf, p->s + start, nlen);\n"
"        numbuf[nlen] = '\\0';\n"
"        if (is_float) {\n"
"            RoJson *j = ro_json_new(3);\n"
"            j->f = strtod(numbuf, NULL);\n"
"            return j;\n"
"        }\n"
"        errno = 0;\n"
"        long long ll = strtoll(numbuf, NULL, 10);\n"
"        if (errno == ERANGE && numbuf[0] != '-') {\n"
"            RoJson *j = ro_json_new(2);\n"
"            j->unsig = 1;\n"
"            j->i = (int64_t)strtoull(numbuf, NULL, 10);\n"
"            return j;\n"
"        }\n"
"        if (errno == ERANGE) {\n"
"            RoJson *j = ro_json_new(3);\n"
"            j->f = strtod(numbuf, NULL);\n"
"            return j;\n"
"        }\n"
"        RoJson *j = ro_json_new(2);\n"
"        j->i = (int64_t)ll;\n"
"        return j;\n"
"    }\n"
"}\n"
"static RoJson *ro_json_parse(const char *text) {\n"
"    RoJsonParse p;\n"
"    p.s = text ? text : \"\";\n"
"    p.len = strlen(p.s);\n"
"    p.pos = 0;\n"
"    RoJson *j = ro_json_parse_value(&p, 0);\n"
"    ro_json_skip_ws(&p);\n"
"    if (p.pos != p.len) ro_json_parse_die(&p, \"trailing characters after the JSON value\");\n"
"    return j;\n"
"}\n"
"static char *ro_json_read_file(const char *path) {\n"
"    FILE *f = fopen(path, \"rb\");\n"
"    if (!f) {\n"
"        char buf[640];\n"
"        snprintf(buf, sizeof buf, \"could not read file \\\"%s\\\": %s\", path, strerror(errno));\n"
"        ro_json_die(\"file\", buf);\n"
"    }\n"
"    StrBuf sb = {0};\n"
"    char chunk[65536];\n"
"    size_t n;\n"
"    while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) {\n"
"        if (sb.len + n + 1 > sb.cap) {\n"
"            while (sb.len + n + 1 > sb.cap) sb.cap = sb.cap ? sb.cap * 2 : 256;\n"
"            sb.buf = xrealloc(sb.buf, sb.cap);\n"
"        }\n"
"        memcpy(sb.buf + sb.len, chunk, n);\n"
"        sb.len += n;\n"
"        sb.buf[sb.len] = '\\0';\n"
"    }\n"
"    fclose(f);\n"
"    return sb.buf ? sb.buf : xstrdup2(\"\");\n"
"}\n"
"static void ro_json_write_file(const char *path, const char *text) {\n"
"    FILE *f = fopen(path, \"wb\");\n"
"    if (!f) {\n"
"        char buf[640];\n"
"        snprintf(buf, sizeof buf, \"could not write file \\\"%s\\\": %s\", path, strerror(errno));\n"
"        ro_json_die(\"file\", buf);\n"
"    }\n"
"    size_t len = strlen(text);\n"
"    if (len && fwrite(text, 1, len, f) != len) {\n"
"        char buf[640];\n"
"        snprintf(buf, sizeof buf, \"could not write file \\\"%s\\\": %s\", path, strerror(errno));\n"
"        fclose(f);\n"
"        ro_json_die(\"file\", buf);\n"
"    }\n"
"    fclose(f);\n"
"}\n"
"static RoJson *ro_json_find_key(RoJson *o, const char *key) {\n"
"    if (!o || o->kind != 6) return NULL;\n"
"    for (int i = 0; i < o->count; i++)\n"
"        if (strcmp(o->keys[i], key) == 0) return o->items[i];\n"
"    return NULL;\n"
"}\n"
"static RoJson *ro_json_get_field(RoJson *j, const char *name) {\n"
"    char buf[640];\n"
"    if (!j || j->kind != 6) {\n"
"        snprintf(buf, sizeof buf, \"cannot read field '%s' of a json %s\", name, ro_json_kind_name(j ? j->kind : 0));\n"
"        ro_json_die(\"type\", buf);\n"
"    }\n"
"    RoJson *c = ro_json_find_key(j, name);\n"
"    if (!c) {\n"
"        snprintf(buf, sizeof buf, \"json object has no key \\\"%s\\\"\", name);\n"
"        ro_json_die(\"range\", buf);\n"
"    }\n"
"    return c;\n"
"}\n"
"static RoJson *ro_json_get_key(RoJson *j, const char *key) {\n"
"    char buf[640];\n"
"    if (!j || j->kind != 6) {\n"
"        snprintf(buf, sizeof buf, \"cannot index a json %s with a string\", ro_json_kind_name(j ? j->kind : 0));\n"
"        ro_json_die(\"type\", buf);\n"
"    }\n"
"    RoJson *c = ro_json_find_key(j, key);\n"
"    if (!c) {\n"
"        snprintf(buf, sizeof buf, \"json object has no key \\\"%s\\\"\", key);\n"
"        ro_json_die(\"range\", buf);\n"
"    }\n"
"    return c;\n"
"}\n"
"static RoJson *ro_json_get_index(RoJson *j, int64_t idx) {\n"
"    char buf[640];\n"
"    if (!j || j->kind != 5) {\n"
"        snprintf(buf, sizeof buf, \"cannot index a json %s with an integer\", ro_json_kind_name(j ? j->kind : 0));\n"
"        ro_json_die(\"type\", buf);\n"
"    }\n"
"    if (idx < 0 || idx >= j->count) {\n"
"        snprintf(buf, sizeof buf, \"json array index %lld out of bounds for length %d\", (long long)idx, j->count);\n"
"        ro_json_die(\"range\", buf);\n"
"    }\n"
"    return j->items[idx];\n"
"}\n"
"static int64_t ro_json_len(RoJson *j) {\n"
"    char buf[160];\n"
"    if (!j || (j->kind != 4 && j->kind != 5 && j->kind != 6)) {\n"
"        snprintf(buf, sizeof buf, \"json %s has no length\", ro_json_kind_name(j ? j->kind : 0));\n"
"        ro_json_die(\"type\", buf);\n"
"    }\n"
"    if (j->kind == 4) {\n"
"        int64_t n = 0;\n"
"        for (const unsigned char *p = (const unsigned char *)(j->s ? j->s : \"\"); *p; p++)\n"
"            if ((*p & 0xC0) != 0x80) n++;\n"
"        return n;\n"
"    }\n"
"    return j->count;\n"
"}\n"
"static int64_t ro_json_field_len(RoJson *j) {\n"
"    if (j && (j->kind == 4 || j->kind == 5 || j->kind == 6)) return ro_json_len(j);\n"
"    char buf[160];\n"
"    snprintf(buf, sizeof buf, \"cannot read field 'len' of a json %s\", ro_json_kind_name(j ? j->kind : 0));\n"
"    ro_json_die(\"type\", buf);\n"
"}\n"
"static _Noreturn void ro_json_die_expected(const char *what, RoJson *j) {\n"
"    char buf[200];\n"
"    snprintf(buf, sizeof buf, \"expected %s but got json %s\", what, ro_json_kind_name(j ? j->kind : 0));\n"
"    ro_json_die(\"type\", buf);\n"
"}\n"
"static int64_t ro_json_float_to_i64(double v) {\n"
"    if (isnan(v)) return 0;\n"
"    if (v >= 9223372036854775808.0) return INT64_MAX;\n"
"    if (v <= -9223372036854775809.0) return INT64_MIN;\n"
"    return (int64_t)v;\n"
"}\n"
"static int64_t ro_json_as_i64(RoJson *j) {\n"
"    if (!j || j->kind == 0 || j->kind == 4 || j->kind == 5 || j->kind == 6)\n"
"        ro_json_die_expected(\"an integer\", j);\n"
"    if (j->kind == 1) return j->b ? 1 : 0;\n"
"    if (j->kind == 3) return ro_json_float_to_i64(j->f);\n"
"    return j->i;\n"
"}\n"
"static double ro_json_as_f64(RoJson *j) {\n"
"    if (!j || j->kind == 0 || j->kind == 4 || j->kind == 5 || j->kind == 6)\n"
"        ro_json_die_expected(\"a float\", j);\n"
"    if (j->kind == 1) return j->b ? 1.0 : 0.0;\n"
"    if (j->kind == 3) return j->f;\n"
"    return j->unsig ? (double)(uint64_t)j->i : (double)j->i;\n"
"}\n"
"static int ro_json_as_bool(RoJson *j) {\n"
"    if (!j || j->kind != 1) ro_json_die_expected(\"a boolean\", j);\n"
"    return j->b;\n"
"}\n"
"static int64_t ro_json_as_char(RoJson *j) {\n"
"    if (!j || j->kind != 4) ro_json_die_expected(\"a character\", j);\n"
"    const unsigned char *p = (const unsigned char *)(j->s ? j->s : \"\");\n"
"    if (!*p) ro_json_die_expected(\"a character\", j);\n"
"    int64_t cp = 0;\n"
"    int need = (*p < 0x80) ? 1 : (*p >= 0xF0) ? 4 : (*p >= 0xE0) ? 3 : (*p >= 0xC0) ? 2 : 0;\n"
"    if (need == 0) ro_json_die_expected(\"a character\", j);\n"
"    cp = *p & (need == 1 ? 0x7F : need == 2 ? 0x1F : need == 3 ? 0x0F : 0x07);\n"
"    for (int i = 1; i < need; i++) {\n"
"        if ((p[i] & 0xC0) != 0x80) ro_json_die_expected(\"a character\", j);\n"
"        cp = (cp << 6) | (p[i] & 0x3F);\n"
"    }\n"
"    if (p[need] != '\\0') ro_json_die_expected(\"a character\", j);\n"
"    return cp;\n"
"}\n"
"static char *ro_json_as_string(RoJson *j) {\n"
"    if (j && j->kind == 4) return ro_str_box_take(xstrdup2(j->s ? j->s : \"\"));\n"
"    return ro_str_box_take(ro_json_serialize(j, 0));\n"
"}\n"
"static RoJson *ro_json_new_null(void) { return ro_json_new(0); }\n"
"static RoJson *ro_json_new_int(int64_t v) { RoJson *j = ro_json_new(2); j->i = v; return j; }\n"
"static RoJson *ro_json_new_uint(uint64_t v) { RoJson *j = ro_json_new(2); j->unsig = 1; j->i = (int64_t)v; return j; }\n"
"static RoJson *ro_json_new_float(double v) { RoJson *j = ro_json_new(3); j->f = v; return j; }\n"
"static RoJson *ro_json_new_bool(int v) { RoJson *j = ro_json_new(1); j->b = v ? 1 : 0; return j; }\n"
"static RoJson *ro_json_new_string(const char *s) { RoJson *j = ro_json_new(4); j->s = xstrdup2(s ? s : \"\"); return j; }\n"
"static RoJson *ro_json_new_char(int64_t cp) {\n"
"    RoJson *j = ro_json_new(4);\n"
"    StrBuf sb = {0};\n"
"    ro_json_utf8_put(&sb, cp);\n"
"    j->s = sb.buf ? sb.buf : xstrdup2(\"\");\n"
"    return j;\n"
"}\n"
"static RoJson *ro_json_new_array(void) { return ro_json_new(5); }\n"
"static RoJson *ro_json_new_object(void) { return ro_json_new(6); }\n"
"static void ro_fmt_json(StrBuf *sb, const void *p) {\n"
"    RoJson *j = (RoJson *)p;\n"
"    if (j && j->kind == 4) {\n"
"        sb_puts(sb, j->s ? j->s : \"\");\n"
"        return;\n"
"    }\n"
"    ro_json_serialize_into(sb, j, 0, 0);\n"
"}\n"
"static RoVal ro_box_json(RoJson *j) {\n"
"    RoVal v;\n"
"    v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"json\";\n"
"    v.ptr = j; v.fmt = ro_fmt_json;\n"
"    return v;\n"
"}\n"
;

static int em_prog_mentions_json(void) {
    Program *pr = g_em->prog;
    if (!pr) return 0;
    for (int i = 0; i < pr->func_count; i++) {
        FuncDef *f = &pr->funcs[i];
        if (f->ret_type && strstr(f->ret_type, "json")) return 1;
        for (int k = 0; k < f->param_count; k++)
            if (f->param_types[k] && strstr(f->param_types[k], "json")) return 1;
    }
    for (int i = 0; i < pr->class_count; i++)
        for (int k = 0; k < pr->classes[i].field_count; k++)
            if (pr->classes[i].fields[k].decl_type && strstr(pr->classes[i].fields[k].decl_type, "json")) return 1;
    return 0;
}

static const char EM_CONC_PRELUDE[] =
"#include <pthread.h>\n"
"#include <setjmp.h>\n"
"#include <signal.h>\n"
"#ifndef _WIN32\n"
"#include <sys/mman.h>\n"
"#endif\n"
"#ifdef _WIN32\n"
"#define PROT_READ 0x1\n"
"#define PROT_WRITE 0x2\n"
"#define MAP_SHARED 0x01\n"
"#define MAP_ANONYMOUS 0x20\n"
"#define MAP_FAILED ((void *)-1)\n"
"static pid_t ro_conc_fork(void) { return -1; }\n"
"#else\n"
"static pid_t ro_conc_fork(void) { return fork(); }\n"
"#endif\n"
"#include <poll.h>\n"
"/* Concurrency (thread/multiproc/asyncio import): jobs, shared\n"
" * counters, locks/events/semaphores/conditions/barriers/queues.\n"
" * Messages/codes mirror the interpreter in rolang.c. */\n"
"typedef struct RoLock RoLock;\n"
"struct RoLock {\n"
"    pthread_mutex_t mu;\n"
"    pthread_t owner;\n"
"    int owner_valid;\n"
"    int refcount;\n"
"};\n"
"typedef struct RoEvent RoEvent;\n"
"struct RoEvent {\n"
"    pthread_mutex_t mu;\n"
"    pthread_cond_t cond;\n"
"    int flag;\n"
"    int refcount;\n"
"};\n"
"typedef struct RoSem RoSem;\n"
"struct RoSem {\n"
"    pthread_mutex_t mu;\n"
"    pthread_cond_t cond;\n"
"    int64_t value;\n"
"    int refcount;\n"
"};\n"
"typedef struct RoCond RoCond;\n"
"struct RoCond {\n"
"    RoLock *lock;\n"
"    pthread_cond_t cond;\n"
"    uint64_t gen;\n"
"    int refcount;\n"
"};\n"
"typedef struct RoBarrier RoBarrier;\n"
"struct RoBarrier {\n"
"    pthread_mutex_t mu;\n"
"    pthread_cond_t cond;\n"
"    int total;\n"
"    int arrived;\n"
"    uint64_t gen;\n"
"    int refcount;\n"
"};\n"
"typedef struct RoQueue RoQueue;\n"
"struct RoQueue {\n"
"    pthread_mutex_t mu;\n"
"    pthread_cond_t cond;\n"
"    RoVal *items;\n"
"    int count, cap;\n"
"    int refcount;\n"
"};\n"
"typedef struct RoShared RoShared;\n"
"struct RoShared {\n"
"    pthread_mutex_t mu;\n"
"    int64_t value;\n"
"};\n"
"typedef struct RoJob RoJob;\n"
"struct RoJob {\n"
"    int kind;                   /* 0 thread, 1 process, 2 task, 3 timer */\n"
"    int refcount;\n"
"    int slot;\n"
"    pthread_t th;\n"
"    int th_started, joined;\n"
"    pid_t pid;\n"
"    int read_fd, write_fd;\n"
"    int reaped, status;\n"
"    pthread_mutex_t mu;\n"
"    pthread_cond_t cond;\n"
"    volatile int done; volatile int cancelled; int has_result;\n"
"    RoVal result;\n"
"    char *raw;\n"
"};\n"
"static _Noreturn void ro_conc_die(const char *kind, const char *msg) {\n"
"    int code = strcmp(kind, \"file\") == 0 ? 2 :\n"
"               strcmp(kind, \"type\") == 0 ? 4 :\n"
"               strcmp(kind, \"range\") == 0 ? 5 :\n"
"               strcmp(kind, \"parse\") == 0 ? 6 : 10;\n"
"    fprintf(stderr, \"error[%s]: %s\\n\", kind, msg);\n"
"    exit(code);\n"
"}\n"
"static void *ro_conc_alloc(size_t size) {\n"
"    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE,\n"
"                   MAP_SHARED | MAP_ANONYMOUS, -1, 0);\n"
"    if (p == MAP_FAILED) p = xmalloc(size);\n"
"    memset(p, 0, size);\n"
"    return p;\n"
"}\n"
"static void ro_conc_init_mutex(pthread_mutex_t *mu) {\n"
"    pthread_mutexattr_t attr;\n"
"    pthread_mutexattr_init(&attr);\n"
"    pthread_mutexattr_setpshared(&attr, PTHREAD_PROCESS_SHARED);\n"
"    pthread_mutex_init(mu, &attr);\n"
"    pthread_mutexattr_destroy(&attr);\n"
"}\n"
"static void ro_conc_init_cond(pthread_cond_t *cond) {\n"
"    pthread_condattr_t attr;\n"
"    pthread_condattr_init(&attr);\n"
"    pthread_condattr_setpshared(&attr, PTHREAD_PROCESS_SHARED);\n"
"    pthread_cond_init(cond, &attr);\n"
"    pthread_condattr_destroy(&attr);\n"
"}\n"
"static void ro_conc_slice_ts(struct timespec *ts, int64_t slice_ms) {\n"
"    clock_gettime(CLOCK_REALTIME, ts);\n"
"    ts->tv_sec += (time_t)(slice_ms / 1000);\n"
"    ts->tv_nsec += (long)((slice_ms % 1000) * 1000000LL);\n"
"    if (ts->tv_nsec >= 1000000000L) { ts->tv_sec++; ts->tv_nsec -= 1000000000L; }\n"
"}\n"
"static RoLock *ro_lock_new(void) {\n"
"    RoLock *l = ro_conc_alloc(sizeof(RoLock));\n"
"    ro_conc_init_mutex(&l->mu);\n"
"    l->refcount = 1;\n"
"    return l;\n"
"}\n"
"static void ro_lock_release(RoLock *l) {\n"
"    if (!l) return;\n"
"    if (__sync_sub_and_fetch(&l->refcount, 1) > 0) return;\n"
"    pthread_mutex_destroy(&l->mu);\n"
"    munmap(l, sizeof(RoLock));\n"
"}\n"
"static RoEvent *ro_event_new(void) {\n"
"    RoEvent *e = ro_conc_alloc(sizeof(RoEvent));\n"
"    ro_conc_init_mutex(&e->mu);\n"
"    ro_conc_init_cond(&e->cond);\n"
"    e->refcount = 1;\n"
"    return e;\n"
"}\n"
"static void ro_event_release(RoEvent *e) {\n"
"    if (!e) return;\n"
"    if (__sync_sub_and_fetch(&e->refcount, 1) > 0) return;\n"
"    pthread_mutex_destroy(&e->mu);\n"
"    pthread_cond_destroy(&e->cond);\n"
"    munmap(e, sizeof(RoEvent));\n"
"}\n"
"static RoSem *ro_sem_new(int64_t value) {\n"
"    RoSem *s = ro_conc_alloc(sizeof(RoSem));\n"
"    ro_conc_init_mutex(&s->mu);\n"
"    ro_conc_init_cond(&s->cond);\n"
"    s->value = value;\n"
"    s->refcount = 1;\n"
"    return s;\n"
"}\n"
"static void ro_sem_release(RoSem *s) {\n"
"    if (!s) return;\n"
"    if (__sync_sub_and_fetch(&s->refcount, 1) > 0) return;\n"
"    pthread_mutex_destroy(&s->mu);\n"
"    pthread_cond_destroy(&s->cond);\n"
"    munmap(s, sizeof(RoSem));\n"
"}\n"
"static RoCond *ro_cond_new(RoLock *lock) {\n"
"    RoCond *c = ro_conc_alloc(sizeof(RoCond));\n"
"    ro_conc_init_cond(&c->cond);\n"
"    c->lock = lock;\n"
"    if (lock) __sync_add_and_fetch(&lock->refcount, 1);\n"
"    c->refcount = 1;\n"
"    return c;\n"
"}\n"
"static void ro_cond_release(RoCond *c) {\n"
"    if (!c) return;\n"
"    if (__sync_sub_and_fetch(&c->refcount, 1) > 0) return;\n"
"    if (c->lock) ro_lock_release(c->lock);\n"
"    pthread_cond_destroy(&c->cond);\n"
"    munmap(c, sizeof(RoCond));\n"
"}\n"
"static RoBarrier *ro_barrier_new(int total) {\n"
"    RoBarrier *b = ro_conc_alloc(sizeof(RoBarrier));\n"
"    ro_conc_init_mutex(&b->mu);\n"
"    ro_conc_init_cond(&b->cond);\n"
"    b->total = total;\n"
"    b->refcount = 1;\n"
"    return b;\n"
"}\n"
"static void ro_barrier_release(RoBarrier *b) {\n"
"    if (!b) return;\n"
"    if (__sync_sub_and_fetch(&b->refcount, 1) > 0) return;\n"
"    pthread_mutex_destroy(&b->mu);\n"
"    pthread_cond_destroy(&b->cond);\n"
"    munmap(b, sizeof(RoBarrier));\n"
"}\n"
"static RoQueue *ro_queue_new(void) {\n"
"    RoQueue *q = ro_conc_alloc(sizeof(RoQueue));\n"
"    ro_conc_init_mutex(&q->mu);\n"
"    ro_conc_init_cond(&q->cond);\n"
"    q->refcount = 1;\n"
"    return q;\n"
"}\n"
"static void ro_queue_release(RoQueue *q) {\n"
"    if (!q) return;\n"
"    if (__sync_sub_and_fetch(&q->refcount, 1) > 0) return;\n"
"    /* Queued values were retained at put time; leftovers leak. */\n"
"    free(q->items);\n"
"    pthread_mutex_destroy(&q->mu);\n"
"    pthread_cond_destroy(&q->cond);\n"
"    munmap(q, sizeof(RoQueue));\n"
"}\n"
"static RoShared *ro_shared_new(int64_t value) {\n"
"    RoShared *b = ro_conc_alloc(sizeof(RoShared));\n"
"    ro_conc_init_mutex(&b->mu);\n"
"    b->value = value;\n"
"    return b;\n"
"}\n"
"static void ro_shared_release(RoShared *b) { (void)b; }\n"
"static int64_t ro_shared_read(RoShared *b) {\n"
"    pthread_mutex_lock(&b->mu);\n"
"    int64_t v = b->value;\n"
"    pthread_mutex_unlock(&b->mu);\n"
"    return v;\n"
"}\n"
"static void ro_shared_add(RoShared *b, int64_t delta) {\n"
"    pthread_mutex_lock(&b->mu);\n"
"    b->value += delta;\n"
"    pthread_mutex_unlock(&b->mu);\n"
"}\n"
"static void ro_shared_set(RoShared *b, int64_t v) {\n"
"    pthread_mutex_lock(&b->mu);\n"
"    b->value = v;\n"
"    pthread_mutex_unlock(&b->mu);\n"
"}\n"
"/* Jobs */\n"
"static _Thread_local RoJob *ro_conc_cur;\n"
"static _Thread_local jmp_buf ro_conc_jb;\n"
"static _Thread_local int ro_conc_jb_on;\n"
"static long ro_conc_slot_counter;\n"
"static int ro_job_guard_begin(RoJob *b) {\n"
"    ro_conc_cur = b;\n"
"    ro_conc_jb_on = 1;\n"
"    return setjmp(ro_conc_jb);\n"
"}\n"
"static void ro_conc_check(void) {\n"
"    if (ro_conc_cur && ro_conc_cur->cancelled && ro_conc_jb_on)\n"
"        longjmp(ro_conc_jb, 1);\n"
"}\n"
"static void ro_job_sleep_ms(int64_t ms) {\n"
"    int64_t done = 0;\n"
"    while (done < ms) {\n"
"        ro_conc_check();\n"
"        int64_t slice = ms - done < 5 ? ms - done : 5;\n"
"        struct timespec ts;\n"
"        ts.tv_sec = (time_t)(slice / 1000);\n"
"        ts.tv_nsec = (long)((slice % 1000) * 1000000LL);\n"
"        while (nanosleep(&ts, &ts) != 0 && errno == EINTR) ro_conc_check();\n"
"        done += slice;\n"
"    }\n"
"    ro_conc_check();\n"
"}\n"
"static const char *ro_job_kind_word(int kind) {\n"
"    switch (kind) {\n"
"        case 1: return \"process\";\n"
"        case 2: return \"task\";\n"
"        case 3: return \"timer\";\n"
"        default: return \"thread\";\n"
"    }\n"
"}\n"
"static RoJob *ro_job_new(int kind) {\n"
"    RoJob *b = xmalloc(sizeof(RoJob));\n"
"    memset(b, 0, sizeof *b);\n"
"    b->kind = kind;\n"
"    b->refcount = 1;\n"
"    b->slot = (int)__sync_add_and_fetch(&ro_conc_slot_counter, 1);\n"
"    b->read_fd = -1;\n"
"    b->write_fd = -1;\n"
"    pthread_mutex_init(&b->mu, NULL);\n"
"    pthread_cond_init(&b->cond, NULL);\n"
"    return b;\n"
"}\n"
"static void ro_job_release(RoJob *b) {\n"
"    if (!b) return;\n"
"    if (__sync_sub_and_fetch(&b->refcount, 1) > 0) return;\n"
"    if (!b->done && b->kind != 1 && b->th_started && !b->joined) {\n"
"        pthread_detach(b->th);\n"
"        return;   /* leak: detached worker still uses this box */\n"
"    }\n"
"    free(b->raw);\n"
"    pthread_mutex_destroy(&b->mu);\n"
"    pthread_cond_destroy(&b->cond);\n"
"    free(b);\n"
"}\n"
"static void ro_job_finish_result(RoJob *b, RoVal v) {\n"
"    pthread_mutex_lock(&b->mu);\n"
"    if (!b->cancelled) {\n"
"        b->result = v;\n"
"        b->has_result = 1;\n"
"    }\n"
"    b->done = 1;\n"
"    pthread_mutex_unlock(&b->mu);\n"
"    pthread_cond_broadcast(&b->cond);\n"
"}\n"
"static void ro_job_finish_done(RoJob *b) {\n"
"    pthread_mutex_lock(&b->mu);\n"
"    b->done = 1;\n"
"    pthread_mutex_unlock(&b->mu);\n"
"    pthread_cond_broadcast(&b->cond);\n"
"}\n"
"static int64_t ro_job_now_ms(void) {\n"
"    struct timespec ts;\n"
"    clock_gettime(CLOCK_MONOTONIC, &ts);\n"
"    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;\n"
"}\n"
"static void ro_job_join_if_needed(RoJob *b) {\n"
"    pthread_mutex_lock(&b->mu);\n"
"    int need = b->th_started && !b->joined && b->done;\n"
"    if (need) b->joined = 1;\n"
"    pthread_mutex_unlock(&b->mu);\n"
"    if (need) pthread_join(b->th, NULL);\n"
"}\n"
"static int ro_job_wait_timeout(RoJob *b, int64_t timeout_ms) {\n"
"    if (b->kind == 1) {\n"
"        int64_t deadline = timeout_ms >= 0 ? ro_job_now_ms() + timeout_ms : 0;\n"
"        for (;;) {\n"
"            if (b->read_fd < 0 && b->reaped) return 1;\n"
"            ro_conc_check();\n"
"            if (timeout_ms >= 0 && ro_job_now_ms() >= deadline)\n"
"                return b->read_fd < 0 ? 1 : 0;\n"
"            if (b->read_fd < 0) return 1;\n"
"            struct pollfd pfd;\n"
"            pfd.fd = b->read_fd;\n"
"            pfd.events = POLLIN;\n"
"            pfd.revents = 0;\n"
"            int slice = 5;\n"
"            if (timeout_ms >= 0) {\n"
"                int64_t rem = deadline - ro_job_now_ms();\n"
"                if (rem < slice) slice = rem > 0 ? (int)rem : 0;\n"
"            }\n"
"            int pr = poll(&pfd, 1, slice);\n"
"            if (pr > 0 && (pfd.revents & (POLLIN | POLLHUP | POLLERR))) {\n"
"                /* drain frame */\n"
"                StrBuf sb = {0};\n"
"                unsigned char lenbuf[8];\n"
"                size_t got = 0;\n"
"                while (got < sizeof lenbuf) {\n"
"                    ssize_t n = read(b->read_fd, lenbuf + got, sizeof lenbuf - got);\n"
"                    if (n < 0) { if (errno == EINTR) continue; break; }\n"
"                    if (n == 0) break;\n"
"                    got += (size_t)n;\n"
"                }\n"
"                if (got == sizeof lenbuf) {\n"
"                    uint64_t len = 0;\n"
"                    memcpy(&len, lenbuf, sizeof len);\n"
"                    uint64_t remaining = len;\n"
"                    char chunk[8192];\n"
"                    while (remaining > 0) {\n"
"                        size_t want = remaining < sizeof chunk ? (size_t)remaining : sizeof chunk;\n"
"                        ssize_t n = read(b->read_fd, chunk, want);\n"
"                        if (n < 0) { if (errno == EINTR) continue; break; }\n"
"                        if (n == 0) break;\n"
"                        if (sb.len + (size_t)n + 1 > sb.cap) {\n"
"                            while (sb.len + (size_t)n + 1 > sb.cap) sb.cap = sb.cap ? sb.cap * 2 : 256;\n"
"                            sb.buf = xrealloc(sb.buf, sb.cap);\n"
"                        }\n"
"                        memcpy(sb.buf + sb.len, chunk, (size_t)n);\n"
"                        sb.len += (size_t)n;\n"
"                        sb.buf[sb.len] = '\\0';\n"
"                        remaining -= (uint64_t)n;\n"
"                    }\n"
"                }\n"
"                close(b->read_fd);\n"
"                b->read_fd = -1;\n"
"                b->raw = sb.buf ? sb.buf : xstrdup2(\"\");\n"
"                if (!b->reaped) {\n"
"                    int st = 0;\n"
"                    pid_t w;\n"
"                    do { w = waitpid(b->pid, &st, 0); } while (w < 0 && errno == EINTR);\n"
"                    b->status = st;\n"
"                    b->reaped = 1;\n"
"                }\n"
"                ro_job_finish_done(b);\n"
"                return 1;\n"
"            }\n"
"        }\n"
"    }\n"
"    int64_t deadline = timeout_ms >= 0 ? ro_job_now_ms() + timeout_ms : 0;\n"
"    pthread_mutex_lock(&b->mu);\n"
"    while (!b->done) {\n"
"        if (timeout_ms >= 0 && ro_job_now_ms() >= deadline) {\n"
"            pthread_mutex_unlock(&b->mu);\n"
"            return 0;\n"
"        }\n"
"        struct timespec ts;\n"
"        ro_conc_slice_ts(&ts, 5);\n"
"        pthread_cond_timedwait(&b->cond, &b->mu, &ts);\n"
"        if (!b->done) {\n"
"            int cancelled = b->cancelled;\n"
"            pthread_mutex_unlock(&b->mu);\n"
"            if (cancelled) ro_conc_check();\n"
"            pthread_mutex_lock(&b->mu);\n"
"        }\n"
"    }\n"
"    pthread_mutex_unlock(&b->mu);\n"
"    ro_job_join_if_needed(b);\n"
"    return 1;\n"
"}\n"
"static void ro_job_die_canceled(RoJob *b) {\n"
"    char buf[128];\n"
"    snprintf(buf, sizeof buf, \"%s was canceled\", ro_job_kind_word(b->kind));\n"
"    ro_conc_die(\"state\", buf);\n"
"}\n"
"static RoVal ro_job_result(RoJob *b) {\n"
"    (void)ro_job_wait_timeout(b, -1);\n"
"    pthread_mutex_lock(&b->mu);\n"
"    int cancelled = b->cancelled;\n"
"    int has = b->has_result;\n"
"    RoVal v = b->result;\n"
"    pthread_mutex_unlock(&b->mu);\n"
"    if (cancelled) ro_job_die_canceled(b);\n"
"    if (!has) ro_conc_die(\"state\", \"job has no result\");\n"
"    return v;\n"
"}\n"
"static RoVal ro_job_result_timeout(RoJob *b, int64_t timeout_ms) {\n"
"    if (!ro_job_wait_timeout(b, timeout_ms)) {\n"
"        char buf[256];\n"
"        snprintf(buf, sizeof buf, \"job did not finish within %lld milliseconds\", (long long)timeout_ms);\n"
"        ro_conc_die(\"state\", buf);\n"
"    }\n"
"    return ro_job_result(b);\n"
"}\n"
"static RoJson *ro_job_process_json(RoJob *b) {\n"
"    (void)ro_job_wait_timeout(b, -1);\n"
"    pthread_mutex_lock(&b->mu);\n"
"    int cancelled = b->cancelled;\n"
"    pthread_mutex_unlock(&b->mu);\n"
"    if (cancelled) ro_job_die_canceled(b);\n"
"    if (WIFEXITED(b->status) && WEXITSTATUS(b->status) != 0) {\n"
"        char buf[128];\n"
"        snprintf(buf, sizeof buf, \"process exited with code %d\", WEXITSTATUS(b->status));\n"
"        ro_conc_die(\"state\", buf);\n"
"    }\n"
"    if (WIFSIGNALED(b->status)) {\n"
"        char buf[160];\n"
"        snprintf(buf, sizeof buf, \"process was killed by signal %d\", WTERMSIG(b->status));\n"
"        ro_conc_die(\"state\", buf);\n"
"    }\n"
"    if (!b->raw || !b->raw[0]) ro_conc_die(\"state\", \"process ended without a result\");\n"
"    return ro_json_parse(b->raw);\n"
"}\n"
"static RoJson *ro_job_process_json_timeout(RoJob *b, int64_t timeout_ms) {\n"
"    if (!ro_job_wait_timeout(b, timeout_ms)) {\n"
"        char buf[256];\n"
"        snprintf(buf, sizeof buf, \"job did not finish within %lld milliseconds\", (long long)timeout_ms);\n"
"        ro_conc_die(\"state\", buf);\n"
"    }\n"
"    return ro_job_process_json(b);\n"
"}\n"
"static int ro_job_alive(RoJob *b) {\n"
"    if (b->kind == 1) {\n"
"        if (b->reaped) return 0;\n"
"        int st = 0;\n"
"        pid_t w = waitpid(b->pid, &st, WNOHANG);\n"
"        if (w == b->pid) {\n"
"            b->status = st;\n"
"            b->reaped = 1;\n"
"            return 0;\n"
"        }\n"
"        return 1;\n"
"    }\n"
"    pthread_mutex_lock(&b->mu);\n"
"    int done = b->done;\n"
"    pthread_mutex_unlock(&b->mu);\n"
"    return !done;\n"
"}\n"
"static void ro_job_cancel(RoJob *b) {\n"
"    if (b->kind == 0)\n"
"        ro_conc_die(\"state\", \"only async tasks, timers and processes can be canceled\");\n"
"    pthread_mutex_lock(&b->mu);\n"
"    b->cancelled = 1;\n"
"    pthread_mutex_unlock(&b->mu);\n"
"    pthread_cond_broadcast(&b->cond);\n"
"    if (b->kind == 1 && b->pid > 0) kill(b->pid, SIGTERM);\n"
"}\n"
"static int64_t ro_worker_count(void) {\n"
"    long n = sysconf(_SC_NPROCESSORS_ONLN);\n"
"    return n > 0 ? n : 1;\n"
"}\n"
"static int64_t ro_current_worker(void) {\n"
"    return ro_conc_cur ? ro_conc_cur->slot : 0;\n"
"}\n"
"static int ro_job_write_frame(int fd, const char *text) {\n"
"    uint64_t len = (uint64_t)strlen(text);\n"
"    const char *p = (const char *)&len;\n"
"    size_t left = sizeof len;\n"
"    while (left > 0) {\n"
"        ssize_t n = write(fd, p, left);\n"
"        if (n < 0) { if (errno == EINTR) continue; return -1; }\n"
"        p += n;\n"
"        left -= (size_t)n;\n"
"    }\n"
"    p = text;\n"
"    left = (size_t)len;\n"
"    while (left > 0) {\n"
"        ssize_t n = write(fd, p, left);\n"
"        if (n < 0) { if (errno == EINTR) continue; return -1; }\n"
"        p += n;\n"
"        left -= (size_t)n;\n"
"    }\n"
"    return 0;\n"
"}\n"
"static void ro_job_start_thread(RoJob *b, void *(*entry)(void *), void *args) {\n"
"    pthread_attr_t attr;\n"
"    pthread_attr_init(&attr);\n"
"    (void)pthread_attr_setstacksize(&attr, (size_t)64 * 1024 * 1024);\n"
"    int rc = pthread_create(&b->th, &attr, entry, args);\n"
"    pthread_attr_destroy(&attr);\n"
"    if (rc != 0) ro_conc_die(\"state\", \"could not start the thread\");\n"
"    b->th_started = 1;\n"
"}\n"
"/* Sync ops */\n"
"static void ro_lock_op(RoLock *l) {\n"
"    pthread_mutex_lock(&l->mu);\n"
"    l->owner = pthread_self();\n"
"    l->owner_valid = 1;\n"
"}\n"
"static void ro_unlock_op(RoLock *l) {\n"
"    if (!l->owner_valid)\n"
"        ro_conc_die(\"state\", \"cannot unlock a lock that is not locked\");\n"
"    if (!pthread_equal(l->owner, pthread_self()))\n"
"        ro_conc_die(\"state\", \"cannot unlock a lock held by another thread\");\n"
"    l->owner_valid = 0;\n"
"    pthread_mutex_unlock(&l->mu);\n"
"}\n"
"static void ro_conc_check_owner(RoLock *l, const char *ctx) {\n"
"    if (!l->owner_valid || !pthread_equal(l->owner, pthread_self())) {\n"
"        char buf[256];\n"
"        snprintf(buf, sizeof buf, \"%s needs its lock held\", ctx);\n"
"        ro_conc_die(\"state\", buf);\n"
"    }\n"
"}\n"
"static void ro_event_signal(RoEvent *e) {\n"
"    pthread_mutex_lock(&e->mu);\n"
"    e->flag = 1;\n"
"    pthread_mutex_unlock(&e->mu);\n"
"    pthread_cond_broadcast(&e->cond);\n"
"}\n"
"static void ro_event_clear(RoEvent *e) {\n"
"    pthread_mutex_lock(&e->mu);\n"
"    e->flag = 0;\n"
"    pthread_mutex_unlock(&e->mu);\n"
"}\n"
"static int ro_event_wait(RoEvent *e, int64_t timeout_ms) {\n"
"    pthread_mutex_lock(&e->mu);\n"
"    int64_t waited = 0;\n"
"    while (!e->flag) {\n"
"        if (timeout_ms >= 0 && waited >= timeout_ms) {\n"
"            pthread_mutex_unlock(&e->mu);\n"
"            return 0;\n"
"        }\n"
"        int64_t slice = 5;\n"
"        if (timeout_ms >= 0 && timeout_ms - waited < slice) slice = timeout_ms - waited;\n"
"        if (slice <= 0) slice = 0;\n"
"        struct timespec ts;\n"
"        ro_conc_slice_ts(&ts, slice);\n"
"        pthread_cond_timedwait(&e->cond, &e->mu, &ts);\n"
"        waited += slice;\n"
"        if (!e->flag) {\n"
"            pthread_mutex_unlock(&e->mu);\n"
"            ro_conc_check();\n"
"            pthread_mutex_lock(&e->mu);\n"
"        }\n"
"    }\n"
"    pthread_mutex_unlock(&e->mu);\n"
"    return 1;\n"
"}\n"
"static void ro_sem_acquire(RoSem *s) {\n"
"    pthread_mutex_lock(&s->mu);\n"
"    while (s->value <= 0) {\n"
"        struct timespec ts;\n"
"        ro_conc_slice_ts(&ts, 5);\n"
"        pthread_cond_timedwait(&s->cond, &s->mu, &ts);\n"
"        if (s->value <= 0) {\n"
"            pthread_mutex_unlock(&s->mu);\n"
"            ro_conc_check();\n"
"            pthread_mutex_lock(&s->mu);\n"
"        }\n"
"    }\n"
"    s->value--;\n"
"    pthread_mutex_unlock(&s->mu);\n"
"}\n"
"static void ro_sem_give(RoSem *s) {\n"
"    pthread_mutex_lock(&s->mu);\n"
"    s->value++;\n"
"    pthread_mutex_unlock(&s->mu);\n"
"    pthread_cond_signal(&s->cond);\n"
"}\n"
"static void ro_barrier_wait(RoBarrier *b) {\n"
"    if (b->total < 1) ro_conc_die(\"state\", \"barrier size must be positive\");\n"
"    pthread_mutex_lock(&b->mu);\n"
"    uint64_t gen = b->gen;\n"
"    b->arrived++;\n"
"    if (b->arrived >= b->total) {\n"
"        b->arrived = 0;\n"
"        b->gen++;\n"
"        pthread_cond_broadcast(&b->cond);\n"
"        pthread_mutex_unlock(&b->mu);\n"
"        return;\n"
"    }\n"
"    while (b->gen == gen) {\n"
"        struct timespec ts;\n"
"        ro_conc_slice_ts(&ts, 5);\n"
"        pthread_cond_timedwait(&b->cond, &b->mu, &ts);\n"
"        if (b->gen == gen) {\n"
"            pthread_mutex_unlock(&b->mu);\n"
"            ro_conc_check();\n"
"            pthread_mutex_lock(&b->mu);\n"
"        }\n"
"    }\n"
"    pthread_mutex_unlock(&b->mu);\n"
"}\n"
"static void ro_cond_wait_op(RoCond *c) {\n"
"    RoLock *l = c->lock;\n"
"    ro_conc_check_owner(l, \"wait on a condition\");\n"
"    uint64_t gen = c->gen;\n"
"    while (c->gen == gen) {\n"
"        struct timespec ts;\n"
"        ro_conc_slice_ts(&ts, 5);\n"
"        pthread_cond_timedwait(&c->cond, &l->mu, &ts);\n"
"        if (c->gen == gen) {\n"
"            /* timed out a slice: mutex is held again by us */\n"
"            pthread_mutex_unlock(&l->mu);\n"
"            ro_conc_check();\n"
"            pthread_mutex_lock(&l->mu);\n"
"            l->owner = pthread_self();\n"
"            l->owner_valid = 1;\n"
"        }\n"
"    }\n"
"    l->owner = pthread_self();\n"
"    l->owner_valid = 1;\n"
"}\n"
"static void ro_cond_signal_op(RoCond *c, const char *ctx) {\n"
"    ro_conc_check_owner(c->lock, ctx);\n"
"    __sync_add_and_fetch(&c->gen, 1);\n"
"    pthread_cond_broadcast(&c->cond);\n"
"}\n"
"static void ro_queue_put(RoQueue *q, RoVal v) {\n"
"    if (v.tag == 4 && v.s) ro_str_retain(v.s);\n"
"    pthread_mutex_lock(&q->mu);\n"
"    if (q->count >= q->cap) {\n"
"        q->cap = q->cap ? q->cap * 2 : 8;\n"
"        q->items = xrealloc(q->items, (size_t)q->cap * sizeof(RoVal));\n"
"    }\n"
"    q->items[q->count++] = v;\n"
"    pthread_mutex_unlock(&q->mu);\n"
"    pthread_cond_signal(&q->cond);\n"
"}\n"
"static int ro_queue_take(RoQueue *q, RoVal *out, int64_t timeout_ms) {\n"
"    pthread_mutex_lock(&q->mu);\n"
"    int64_t waited = 0;\n"
"    while (q->count == 0) {\n"
"        if (timeout_ms >= 0 && waited >= timeout_ms) {\n"
"            pthread_mutex_unlock(&q->mu);\n"
"            return 0;\n"
"        }\n"
"        int64_t slice = 5;\n"
"        if (timeout_ms >= 0 && timeout_ms - waited < slice) slice = timeout_ms - waited;\n"
"        if (slice <= 0) slice = 0;\n"
"        struct timespec ts;\n"
"        ro_conc_slice_ts(&ts, slice);\n"
"        pthread_cond_timedwait(&q->cond, &q->mu, &ts);\n"
"        waited += slice;\n"
"        if (q->count == 0) {\n"
"            pthread_mutex_unlock(&q->mu);\n"
"            ro_conc_check();\n"
"            pthread_mutex_lock(&q->mu);\n"
"        }\n"
"    }\n"
"    *out = q->items[0];\n"
"    memmove(q->items, q->items + 1, sizeof(RoVal) * (size_t)(q->count - 1));\n"
"    q->count--;\n"
"    pthread_mutex_unlock(&q->mu);\n"
"    return 1;\n"
"}\n"
"static int64_t ro_queue_size(RoQueue *q) {\n"
"    pthread_mutex_lock(&q->mu);\n"
"    int64_t n = q->count;\n"
"    pthread_mutex_unlock(&q->mu);\n"
"    return n;\n"
"}\n"
"static void ro_fmt_job(StrBuf *sb, const void *p) {\n"
"    const RoJob *b = (const RoJob *)p;\n"
"    sb_puts(sb, \"<job \");\n"
"    sb_puts(sb, ro_job_kind_word(b ? b->kind : 0));\n"
"    sb_putc(sb, '>');\n"
"}\n"
"static RoVal ro_box_job(RoJob *b) {\n"
"    RoVal v;\n"
"    v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"job\";\n"
"    v.ptr = b; v.fmt = ro_fmt_job;\n"
"    return v;\n"
"}\n"
"static void ro_fmt_lock(StrBuf *sb, const void *p) { (void)p; sb_puts(sb, \"<lock>\"); }\n"
"static RoVal ro_box_lock(RoLock *l) {\n"
"    RoVal v; v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"lock\";\n"
"    v.ptr = l; v.fmt = ro_fmt_lock; return v;\n"
"}\n"
"static void ro_fmt_event(StrBuf *sb, const void *p) { (void)p; sb_puts(sb, \"<event>\"); }\n"
"static RoVal ro_box_event(RoEvent *e) {\n"
"    RoVal v; v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"event\";\n"
"    v.ptr = e; v.fmt = ro_fmt_event; return v;\n"
"}\n"
"static void ro_fmt_sem(StrBuf *sb, const void *p) { (void)p; sb_puts(sb, \"<semaphore>\"); }\n"
"static RoVal ro_box_sem(RoSem *s) {\n"
"    RoVal v; v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"semaphore\";\n"
"    v.ptr = s; v.fmt = ro_fmt_sem; return v;\n"
"}\n"
"static void ro_fmt_cond(StrBuf *sb, const void *p) { (void)p; sb_puts(sb, \"<condition>\"); }\n"
"static RoVal ro_box_cond(RoCond *c) {\n"
"    RoVal v; v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"condition\";\n"
"    v.ptr = c; v.fmt = ro_fmt_cond; return v;\n"
"}\n"
"static void ro_fmt_barrier(StrBuf *sb, const void *p) { (void)p; sb_puts(sb, \"<barrier>\"); }\n"
"static RoVal ro_box_barrier(RoBarrier *b) {\n"
"    RoVal v; v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"barrier\";\n"
"    v.ptr = b; v.fmt = ro_fmt_barrier; return v;\n"
"}\n"
"static void ro_fmt_queue(StrBuf *sb, const void *p) { (void)p; sb_puts(sb, \"<queue>\"); }\n"
"static RoVal ro_box_queue(RoQueue *q) {\n"
"    RoVal v; v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"queue\";\n"
"    v.ptr = q; v.fmt = ro_fmt_queue; return v;\n"
"}\n"
"static void ro_fmt_shared(StrBuf *sb, const void *p) {\n"
"    char buf[64];\n"
"    snprintf(buf, sizeof buf, \"%lld\", (long long)(p ? ro_shared_read((RoShared *)p) : 0));\n"
"    sb_puts(sb, buf);\n"
"}\n"
"static RoVal ro_box_shared(RoShared *s) {\n"
"    RoVal v; v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"shared\";\n"
"    v.ptr = s; v.fmt = ro_fmt_shared; return v;\n"
"}\n"
;

static int em_prog_mentions_conc(void) {
    Program *pr = g_em->prog;
    if (!pr) return 0;
    const char *words[] = { "job", "lock", "event", "semaphore", "condition", "barrier", "queue", "shared" };
    for (int i = 0; i < pr->func_count; i++) {
        FuncDef *f = &pr->funcs[i];
        const char *types[64];
        int nt = 0;
        if (f->ret_type) types[nt++] = f->ret_type;
        for (int k = 0; k < f->param_count && nt < 64; k++) types[nt++] = f->param_types[k];
        for (int k = 0; k < nt; k++)
            for (size_t w = 0; w < sizeof(words) / sizeof(words[0]); w++)
                if (types[k] && strcmp(types[k], words[w]) == 0) return 1;
    }
    for (int i = 0; i < pr->class_count; i++)
        for (int k = 0; k < pr->classes[i].field_count; k++) {
            const char *ft = pr->classes[i].fields[k].decl_type;
            for (size_t w = 0; w < sizeof(words) / sizeof(words[0]); w++)
                if (ft && strcmp(ft, words[w]) == 0) return 1;
        }
    return 0;
}

static const char EM_TIME_PRELUDE[] =
"#include <time.h>\n"
"/* Time (time import): clocks, formatting, parsing, parts.\n"
" * Messages/codes mirror the interpreter in rolang.c. */\n"
"extern long int timezone;\n"
"extern int daylight;\n"
"static double ro_time_clock_double(clockid_t id) {\n"
"    struct timespec ts;\n"
"    clock_gettime(id, &ts);\n"
"    return (double)ts.tv_sec + (double)ts.tv_nsec / 1000000000.0;\n"
"}\n"
"static int64_t ro_time_clock_ns(clockid_t id) {\n"
"    struct timespec ts;\n"
"    clock_gettime(id, &ts);\n"
"    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;\n"
"}\n"
"static _Noreturn void ro_time_die_parse(const char *fmt, const char *text) {\n"
"    fprintf(stderr, \"error[parse]: could not parse \\\"%s\\\" with format \\\"%s\\\"\\n\",\n"
"            text ? text : \"\", fmt ? fmt : \"\");\n"
"    exit(6);\n"
"}\n"
"static char *ro_time_format(const char *fmt, double t, int utc, int use_now) {\n"
"    time_t tt = use_now ? time(NULL) : (time_t)t;\n"
"    struct tm tmv;\n"
"    /* 1-entry conversion cache: repeated formatting of the same\n"
"     * timestamp (the common loop shape) skips the tz lookup. */\n"
"    static _Thread_local time_t ro_tm_last_tt;\n"
"    static _Thread_local int ro_tm_last_utc = -1;\n"
"    static _Thread_local struct tm ro_tm_last;\n"
"    struct tm *r;\n"
"    if (!use_now && ro_tm_last_utc == utc && ro_tm_last_tt == tt) { tmv = ro_tm_last; r = &tmv; }\n"
"    else { r = utc ? gmtime_r(&tt, &tmv) : localtime_r(&tt, &tmv); if (r && !use_now) { ro_tm_last_tt = tt; ro_tm_last_utc = utc; ro_tm_last = tmv; } }\n"
"    if (!r) ro_conc_die(\"state\", \"time value out of range\");\n"
"    /* Format-plan cache: strftime re-parses the format string on\n"
"     * every call. Compile the common numeric specs once per format\n"
"     * (thread-local 1-entry) and render directly; anything else\n"
"     * falls back to strftime unchanged. */\n"
"    {\n"
"        static _Thread_local char *ro_tfmt_str;\n"
"        static _Thread_local char ro_tfmt_kind[128];\n"
"        static _Thread_local int ro_tfmt_off[128];\n"
"        static _Thread_local int ro_tfmt_len[128];\n"
"        static _Thread_local int ro_tfmt_nops;\n"
"        static _Thread_local int ro_tfmt_ok;\n"
"        const char *f = fmt ? fmt : \"\";\n"
"        if (!ro_tfmt_str || strcmp(ro_tfmt_str, f)) {\n"
"            free(ro_tfmt_str); ro_tfmt_str = xstrdup2(f);\n"
"            ro_tfmt_nops = 0; ro_tfmt_ok = 1;\n"
"            size_t i = 0;\n"
"            while (f[i] && ro_tfmt_ok) {\n"
"                if (f[i] != '%') { size_t st = i; while (f[i] && f[i] != '%') i++; if (ro_tfmt_nops >= 128) { ro_tfmt_ok = 0; break; } ro_tfmt_kind[ro_tfmt_nops] = 'L'; ro_tfmt_off[ro_tfmt_nops] = (int)st; ro_tfmt_len[ro_tfmt_nops] = (int)(i - st); ro_tfmt_nops++; continue; }\n"
"                i++;\n"
"                char sp = f[i];\n"
"                if (!sp || !strchr(\"YymdHMSjeIkps%\", sp)) { ro_tfmt_ok = 0; break; }\n"
"                if (ro_tfmt_nops >= 128) { ro_tfmt_ok = 0; break; }\n"
"                if (sp == '%') { ro_tfmt_kind[ro_tfmt_nops] = 'L'; ro_tfmt_off[ro_tfmt_nops] = (int)i; ro_tfmt_len[ro_tfmt_nops] = 1; }\n"
"                else { ro_tfmt_kind[ro_tfmt_nops] = sp; ro_tfmt_off[ro_tfmt_nops] = 0; ro_tfmt_len[ro_tfmt_nops] = 0; }\n"
"                ro_tfmt_nops++;\n"
"                i++;\n"
"            }\n"
"        }\n"
"        if (ro_tfmt_ok) {\n"
"            char buf[1024];\n"
"            char *p = buf;\n"
"            int overflow = 0;\n"
"            for (int oi = 0; oi < ro_tfmt_nops && !overflow; oi++) {\n"
"                char k = ro_tfmt_kind[oi];\n"
"                if (k == 'L') { int ln = ro_tfmt_len[oi]; if ((size_t)(p - buf) + (size_t)ln >= sizeof buf) { overflow = 1; break; } memcpy(p, ro_tfmt_str + ro_tfmt_off[oi], (size_t)ln); p += ln; continue; }\n"
"                unsigned long long uv = 0; int negn = 0; char pad = '0'; int wd = 2;\n"
"                switch (k) {\n"
"                    case 'Y': { int y = tmv.tm_year + 1900; if (y < 0) { negn = 1; uv = (unsigned long long)(-(y + 1)) + 1; } else uv = (unsigned long long)y; wd = negn ? 1 : 4; break; }\n"
"                    case 'y': uv = (unsigned long long)((tmv.tm_year + 1900) % 100); if (tmv.tm_year + 1900 < 0) uv = (unsigned long long)((tmv.tm_year + 1900) % 100 + 100) % 100; wd = 2; break;\n"
"                    case 'm': uv = (unsigned long long)(tmv.tm_mon + 1); wd = 2; break;\n"
"                    case 'd': uv = (unsigned long long)tmv.tm_mday; wd = 2; break;\n"
"                    case 'e': uv = (unsigned long long)tmv.tm_mday; wd = 2; pad = ' '; break;\n"
"                    case 'H': uv = (unsigned long long)tmv.tm_hour; wd = 2; break;\n"
"                    case 'k': uv = (unsigned long long)tmv.tm_hour; wd = 2; pad = ' '; break;\n"
"                    case 'I': { int h12 = tmv.tm_hour % 12; uv = (unsigned long long)(h12 == 0 ? 12 : h12); wd = 2; break; }\n"
"                    case 'M': uv = (unsigned long long)tmv.tm_min; wd = 2; break;\n"
"                    case 'S': uv = (unsigned long long)tmv.tm_sec; wd = 2; break;\n"
"                    case 'j': uv = (unsigned long long)(tmv.tm_yday + 1); wd = 3; break;\n"
"                    case 'p': { const char *ap = tmv.tm_hour < 12 ? \"AM\" : \"PM\"; if ((size_t)(p - buf) + 2 >= sizeof buf) { overflow = 1; break; } *p++ = ap[0]; *p++ = ap[1]; continue; }\n"
"                    case 's': { time_t sv = tt; if (sv < 0) { negn = 1; uv = (unsigned long long)(-(sv + 1)) + 1; } else uv = (unsigned long long)sv; wd = 1; break; }\n"
"                    default: overflow = 1; break;\n"
"                }\n"
"                if (overflow) break;\n"
"                { char rev[24]; int rn = 0; if (!uv) rev[rn++] = '0'; while (uv) { rev[rn++] = (char)('0' + (int)(uv % 10)); uv /= 10; } int padn = wd > rn ? wd - rn : 0; if ((size_t)(p - buf) + (size_t)(padn + rn + negn) >= sizeof buf) { overflow = 1; break; } if (pad == ' ') { while (padn-- > 0) *p++ = ' '; if (negn) *p++ = '-'; } else { if (negn) *p++ = '-'; while (padn-- > 0) *p++ = '0'; } while (rn > 0) *p++ = rev[--rn]; }\n"
"            }\n"
"            if (!overflow) { *p = 0; return ro_str_box(buf); }\n"
"        }\n"
"    }\n"
"    char buf[1024];\n"
"    size_t n = strftime(buf, sizeof buf, fmt ? fmt : \"\", &tmv);\n"
"    buf[n] = '\\0';\n"
"    return ro_str_box(buf);\n"
"}\n"
"static double ro_time_parse(const char *fmt, const char *text, int utc) {\n"
"    struct tm tmv;\n"
"    memset(&tmv, 0, sizeof tmv);\n"
"    tmv.tm_isdst = -1;\n"
"    char *end = strptime(text ? text : \"\", fmt ? fmt : \"\", &tmv);\n"
"    if (!end || *end != '\\0') ro_time_die_parse(fmt, text);\n"
"    time_t tt = utc ? timegm(&tmv) : mktime(&tmv);\n"
"    return (double)tt;\n"
"}\n"
"static char *ro_time_readable(double t, int utc, int use_now) {\n"
"    time_t tt = use_now ? time(NULL) : (time_t)t;\n"
"    struct tm tmv;\n"
"    struct tm *r = utc ? gmtime_r(&tt, &tmv) : localtime_r(&tt, &tmv);\n"
"    if (!r) ro_conc_die(\"state\", \"time value out of range\");\n"
"    char buf[64];\n"
"    if (!asctime_r(&tmv, buf)) ro_conc_die(\"state\", \"time value out of range\");\n"
"    size_t n = strlen(buf);\n"
"    while (n && (buf[n - 1] == '\\n' || buf[n - 1] == '\\r')) buf[--n] = '\\0';\n"
"    return ro_str_box(buf);\n"
"}\n"
"static int64_t ro_time_part(double t, int part, int utc) {\n"
"    time_t tt = (time_t)t;\n"
"    struct tm tmv;\n"
"    struct tm *r = utc ? gmtime_r(&tt, &tmv) : localtime_r(&tt, &tmv);\n"
"    if (!r) ro_conc_die(\"state\", \"time value out of range\");\n"
"    switch (part) {\n"
"        case 0: return tmv.tm_year + 1900;\n"
"        case 1: return tmv.tm_mon + 1;\n"
"        case 2: return tmv.tm_mday;\n"
"        case 3: return tmv.tm_hour;\n"
"        case 4: return tmv.tm_min;\n"
"        case 5: return tmv.tm_sec;\n"
"        case 6: return (tmv.tm_wday + 6) % 7;\n"
"        case 7: return tmv.tm_yday + 1;\n"
"        case 8: return tmv.tm_isdst;\n"
"        default: return 0;\n"
"    }\n"
"}\n"
"static int64_t ro_time_altzone(void) {\n"
"    time_t now = time(NULL);\n"
"    struct tm tmv;\n"
"    struct tm *r = localtime_r(&now, &tmv);\n"
"    int year = r ? tmv.tm_year + 1900 : 1970;\n"
"    struct tm summer;\n"
"    memset(&summer, 0, sizeof summer);\n"
"    summer.tm_year = year - 1900;\n"
"    summer.tm_mon = 6;\n"
"    summer.tm_mday = 1;\n"
"    summer.tm_hour = 12;\n"
"    summer.tm_isdst = -1;\n"
"    time_t tt = mktime(&summer);\n"
"    struct tm out;\n"
"    if (!localtime_r(&tt, &out)) return (int64_t)timezone;\n"
"    return -(int64_t)out.tm_gmtoff;\n"
"}\n"
;

static const char EM_FLIP_PRELUDE[] =
"/* ---- Flipper mod (flipper mod; mirrors the generated-C runtime\n"
" * in emit.c: simulated Flipper Zero / Flipper One hardware on the\n"
" * host, identical defaults, formats and errors) ------------------- */\n"
"typedef struct {\n"
"    int device;                 /* 4 flipper zero, 5 flipper one */\n"
"    int64_t subghz_freq;\n"
"    int subghz_counter;\n"
"    int ir_cmd;\n"
"    int tx_count;\n"
"    int terminal_open;\n"
"    double power_w;\n"
"    char *last_subghz, *last_ir, *last_rfid, *last_nfc, *last_ibutton;\n"
"    char *last_ble, *bt_device, *wifi_ssid, *wifi_band, *last_capture;\n"
"    char *gateway, *ssh_host, *firmware, *hotspot;\n"
"    char *store_names[64];\n"
"    char *store_data[64];\n"
"    int store_n;\n"
"} RoFlip;\n"
"struct RoFlipStrList { char **elems; int64_t count, cap; int64_t refcount; };\n"
"enum FlipOp {\n"
"    FLIP_SUBGHZ_LISTEN, FLIP_ANALYZE_WIRELESS, FLIP_RECORD_SUBGHZ,\n"
"    FLIP_REPLAY_SUBGHZ, FLIP_SET_FREQ, FLIP_READ_FREQ, FLIP_GARAGE_SIGNAL,\n"
"    FLIP_TEST_GARAGE, FLIP_GATE_SIGNAL, FLIP_TEST_GATE, FLIP_READ_RFID,\n"
"    FLIP_EMULATE_RFID, FLIP_WRITE_RFID, FLIP_READ_NFC, FLIP_EMULATE_NFC,\n"
"    FLIP_WRITE_NFC, FLIP_ANALYZE_MIFARE, FLIP_READ_IR, FLIP_RECORD_IR,\n"
"    FLIP_IR_TV, FLIP_IR_AC, FLIP_READ_IBUTTON, FLIP_EMULATE_IBUTTON,\n"
"    FLIP_USB_KEYBOARD, FLIP_BADUSB_TEST, FLIP_USB_AUTOMATION,\n"
"    FLIP_BOTH_START,\n"
"    FLIP_BLE_SCAN, FLIP_BLE_CONNECT, FLIP_BLE_SEND, FLIP_BLE_READ,\n"
"    FLIP_MEASURE_VOLTAGE, FLIP_MEASURE_RESISTANCE, FLIP_SENSOR_READ,\n"
"    FLIP_DEBUG, FLIP_BUILD_APP, FLIP_RUN_APP, FLIP_FIRMWARE_EXP,\n"
"    FLIP_INSTALL_FIRMWARE, FLIP_PROTOTYPE, FLIP_MICRO_EXP, FLIP_CREATE_GAME,\n"
"    FLIP_PLAY_GAME, FLIP_STORAGE_SAVE, FLIP_STORAGE_READ, FLIP_STORAGE_DELETE,\n"
"    FLIP_STORAGE_LIST, FLIP_AUTOMATION, FLIP_ACCESS_TEST, FLIP_ACCESS_ANALYZE,\n"
"    FLIP_TX_COUNT,\n"
"    FLIP_ONE_START,\n"
"    FLIP_TERM_OPEN, FLIP_TERM_RUN, FLIP_SSH_CONNECT, FLIP_SSH_RUN,\n"
"    FLIP_LINUX_RUN, FLIP_WRITE_PROGRAM, FLIP_COMPILE_PROGRAM, FLIP_RUN_PROGRAM,\n"
"    FLIP_WIFI_SCAN, FLIP_WIFI_CONNECT, FLIP_WIFI_BAND_SET, FLIP_WIFI_BAND_READ,\n"
"    FLIP_WIFI_MONITOR, FLIP_WIFI_CAPTURE, FLIP_PACKET_ANALYZE, FLIP_PACKET_INJECT,\n"
"    FLIP_ETH_CONNECT, FLIP_ETH_SPEED, FLIP_NET_DISCOVER, FLIP_NET_SCAN,\n"
"    FLIP_PORT_SCAN, FLIP_SERVICE_DETECT, FLIP_NET_MAP, FLIP_NET_TRAFFIC,\n"
"    FLIP_PCAP_CAPTURE, FLIP_PCAP_ANALYZE, FLIP_DNS, FLIP_DHCP, FLIP_FIREWALL,\n"
"    FLIP_NAT, FLIP_ROUTE, FLIP_BRIDGE, FLIP_GATEWAY_SET, FLIP_HOTSPOT,\n"
"    FLIP_ICS, FLIP_VPN_CONNECT, FLIP_LOADBALANCE, FLIP_FAILOVER, FLIP_SEGMENT,\n"
"    FLIP_INTRUSION, FLIP_DEFENSIVE, FLIP_USB_NETWORK, FLIP_USB_SERIAL_OPEN,\n"
"    FLIP_USB_SERIAL_SEND, FLIP_USB_STORAGE, FLIP_M2, FLIP_SDR, FLIP_CELLULAR,\n"
"    FLIP_SATELLITE, FLIP_NVME, FLIP_AI_ACCEL, FLIP_BUILD_LINUX, FLIP_DRIVER,\n"
"    FLIP_DESKTOP, FLIP_MONITOR, FLIP_KEYBOARD, FLIP_MOUSE, FLIP_KODI,\n"
"    FLIP_PLEX, FLIP_POWER\n"
"};\n"
"\n"
"\n"
"static _Noreturn void ro_flip_die(const char *kind, const char *msg) {\n"
"    int code = strcmp(kind, \"range\") == 0 ? 5 : 10;\n"
"    fprintf(stderr, \"error[%s]: %s\\n\", kind, msg);\n"
"    exit(code);\n"
"}\n"
"\n"
"static char *ro_flip_fmt(const char *fmt, ...) {\n"
"    char buf[1024];\n"
"    va_list ap;\n"
"    va_start(ap, fmt);\n"
"    vsnprintf(buf, sizeof buf, fmt, ap);\n"
"    va_end(ap);\n"
"    return xstrdup2(buf);\n"
"}\n"
"\n"
"static uint64_t ro_flip_hash(const char *s) {\n"
"    uint64_t h = 5381;\n"
"    for (const unsigned char *p = (const unsigned char *)(s ? s : \"\"); *p; p++)\n"
"        h = h * 33 + *p;\n"
"    return h;\n"
"}\n"
"\n"
"static void ro_flip_free_fields(RoFlip *r) {\n"
"    free(r->last_subghz); free(r->last_ir); free(r->last_rfid);\n"
"    free(r->last_nfc); free(r->last_ibutton); free(r->last_ble);\n"
"    free(r->bt_device); free(r->wifi_ssid); free(r->wifi_band);\n"
"    free(r->last_capture); free(r->gateway); free(r->ssh_host);\n"
"    free(r->firmware); free(r->hotspot);\n"
"    for (int i = 0; i < r->store_n; i++) {\n"
"        free(r->store_names[i]);\n"
"        free(r->store_data[i]);\n"
"    }\n"
"}\n"
"\n"
"static void ro_flip_reset(RoFlip *r, int device) {\n"
"    ro_flip_free_fields(r);\n"
"    memset(r, 0, sizeof *r);\n"
"    r->device = device;\n"
"    r->subghz_freq = 433920000;\n"
"    r->subghz_counter = 7;\n"
"    r->ir_cmd = 0x10;\n"
"    r->power_w = 7.5;\n"
"    r->last_subghz = xstrdup2(\"CAME 12-bit key=0x2A41 counter=7\");\n"
"    r->last_ir = xstrdup2(\"NEC addr=0x20 cmd=0x10\");\n"
"    r->last_rfid = xstrdup2(\"04:A3:5C:9E\");\n"
"    r->last_nfc = xstrdup2(\"04:8B:22:C1\");\n"
"    r->last_ibutton = xstrdup2(\"0123456789AB\");\n"
"    r->last_ble = xstrdup2(\"hello\");\n"
"    r->wifi_band = xstrdup2(\"2.4GHz\");\n"
"    r->gateway = xstrdup2(\"192.168.1.1\");\n"
"    r->ssh_host = xstrdup2(\"flipper.local\");\n"
"}\n"
"\n"
"static const char *ro_flip_store_get(RoFlip *r, const char *name) {\n"
"    for (int i = 0; i < r->store_n; i++)\n"
"        if (strcmp(r->store_names[i], name) == 0) return r->store_data[i];\n"
"    return NULL;\n"
"}\n"
"\n"
"static void ro_flip_store_set(RoFlip *r, const char *name, const char *data) {\n"
"    for (int i = 0; i < r->store_n; i++) {\n"
"        if (strcmp(r->store_names[i], name) == 0) {\n"
"            free(r->store_data[i]);\n"
"            r->store_data[i] = xstrdup2(data ? data : \"\");\n"
"            return;\n"
"        }\n"
"    }\n"
"    if (r->store_n >= 64) ro_flip_die(\"state\", \"flipper storage is full\");\n"
"    r->store_names[r->store_n] = xstrdup2(name ? name : \"\");\n"
"    r->store_data[r->store_n] = xstrdup2(data ? data : \"\");\n"
"    r->store_n++;\n"
"}\n"
"\n"
"static void ro_flip_store_delete(RoFlip *r, const char *name) {\n"
"    for (int i = 0; i < r->store_n; i++) {\n"
"        if (strcmp(r->store_names[i], name) == 0) {\n"
"            free(r->store_names[i]);\n"
"            free(r->store_data[i]);\n"
"            for (int k = i + 1; k < r->store_n; k++) {\n"
"                r->store_names[k - 1] = r->store_names[k];\n"
"                r->store_data[k - 1] = r->store_data[k];\n"
"            }\n"
"            r->store_n--;\n"
"            return;\n"
"        }\n"
"    }\n"
"    char buf[512];\n"
"    snprintf(buf, sizeof buf, \"no such stored file \\\"%s\\\"\", name ? name : \"\");\n"
"    ro_flip_die(\"range\", buf);\n"
"}\n"
"\n"
"static int ro_flip_has_prefix(const char *s, const char *prefix) {\n"
"    return s && strncmp(s, prefix, strlen(prefix)) == 0;\n"
"}\n"
"\n"
"static int ro_flip_signal_known(const char *s, int gate) {\n"
"    if (s && (ro_flip_has_prefix(s, \"CAME\") || ro_flip_has_prefix(s, \"Keeloq\"))) return 1;\n"
"    if (s && ro_flip_has_prefix(s, \"Princeton\")) return gate ? 1 : 0;\n"
"    return 0;\n"
"}\n"
"\n"
"static void ro_flip_set_field(char **field, const char *value) {\n"
"    free(*field);\n"
"    *field = xstrdup2(value ? value : \"\");\n"
"}\n"
"\n"
"static char *ro_flip_report_raw(RoFlip *r, RoEsp *ert, int op, int aux,\n"
"                         const char *s1, const char *s2, int64_t i1) {\n"
"    (void)ert;\n"
"    (void)aux;\n"
"    (void)s2;\n"
"    (void)i1;\n"
"    switch (op) {\n"
"        case FLIP_SUBGHZ_LISTEN: return xstrdup2(r->last_subghz);\n"
"        case FLIP_ANALYZE_WIRELESS: {\n"
"            long long rssi = 50 + (long long)(ro_flip_hash(r->last_subghz) % 30);\n"
"            return ro_flip_fmt(\"protocol=CAME freq=%lld rssi=-%lld dBm\",\n"
"                            (long long)r->subghz_freq, rssi);\n"
"        }\n"
"        case FLIP_RECORD_SUBGHZ: {\n"
"            r->subghz_counter++;\n"
"            ro_flip_set_field(&r->last_subghz,\n"
"                ro_flip_fmt(\"CAME 12-bit key=0x%04X counter=%d\",\n"
"                         0x2A41 + r->subghz_counter, r->subghz_counter));\n"
"            return xstrdup2(r->last_subghz);\n"
"        }\n"
"        case FLIP_GARAGE_SIGNAL: {\n"
"            r->subghz_counter++;\n"
"            return ro_flip_fmt(\"CAME 12-bit key=0x%04X counter=%d\",\n"
"                            0x2A41 + r->subghz_counter, r->subghz_counter);\n"
"        }\n"
"        case FLIP_GATE_SIGNAL: {\n"
"            r->subghz_counter++;\n"
"            return ro_flip_fmt(\"Princeton key=0x%05X counter=%d\",\n"
"                            0x1A2B3 + r->subghz_counter, r->subghz_counter);\n"
"        }\n"
"        case FLIP_READ_RFID: return xstrdup2(r->last_rfid);\n"
"        case FLIP_READ_NFC: return xstrdup2(r->last_nfc);\n"
"        case FLIP_ANALYZE_MIFARE:\n"
"            return ro_flip_fmt(\"MIFARE Classic 1K uid=%s sectors=16\", r->last_nfc);\n"
"        case FLIP_READ_IR: return xstrdup2(r->last_ir);\n"
"        case FLIP_RECORD_IR: {\n"
"            r->ir_cmd = (r->ir_cmd + 1) & 0xFF;\n"
"            ro_flip_set_field(&r->last_ir,\n"
"                           ro_flip_fmt(\"NEC addr=0x20 cmd=0x%02X\", r->ir_cmd));\n"
"            return xstrdup2(r->last_ir);\n"
"        }\n"
"        case FLIP_READ_IBUTTON: return xstrdup2(r->last_ibutton);\n"
"        case FLIP_BADUSB_TEST: {\n"
"            int lines = 1;\n"
"            for (const char *p = s1 ? s1 : \"\"; *p; p++) if (*p == '\\n') lines++;\n"
"            return ro_flip_fmt(\"simulated %d line(s), 0 keys sent\", lines);\n"
"        }\n"
"        case FLIP_USB_AUTOMATION:\n"
"            return ro_flip_fmt(\"usb task \\\"%s\\\" simulated\", s1 ? s1 : \"\");\n"
"        case FLIP_BLE_READ: return xstrdup2(r->last_ble);\n"
"        case FLIP_DEBUG:\n"
"            return ro_flip_fmt(\"hardware debug report: storage=%d files, tx=%d\",\n"
"                            r->store_n, r->tx_count);\n"
"        case FLIP_BUILD_APP: {\n"
"            char *data = ro_flip_fmt(\"binary:%s\", s1 ? s1 : \"\");\n"
"            ro_flip_store_set(r, s1 ? s1 : \"\", data);\n"
"            free(data);\n"
"            return ro_flip_fmt(\"built %s\", s1 ? s1 : \"\");\n"
"        }\n"
"        case FLIP_RUN_APP: return ro_flip_fmt(\"ran %s\", s1 ? s1 : \"\");\n"
"        case FLIP_FIRMWARE_EXP:\n"
"            return ro_flip_fmt(\"firmware experiment %s loaded\", s1 ? s1 : \"\");\n"
"        case FLIP_PROTOTYPE:\n"
"            return ro_flip_fmt(\"prototype %s ready\", s1 ? s1 : \"\");\n"
"        case FLIP_MICRO_EXP:\n"
"            return ro_flip_fmt(\"microcontroller experiment %s running\", s1 ? s1 : \"\");\n"
"        case FLIP_CREATE_GAME: {\n"
"            char *key = ro_flip_fmt(\"game:%s\", s1 ? s1 : \"\");\n"
"            ro_flip_store_set(r, key, s1 ? s1 : \"\");\n"
"            free(key);\n"
"            return xstrdup2(s1 ? s1 : \"\");\n"
"        }\n"
"        case FLIP_STORAGE_READ: {\n"
"            const char *d = ro_flip_store_get(r, s1 ? s1 : \"\");\n"
"            if (!d) {\n"
"                char buf[512];\n"
"                snprintf(buf, sizeof buf, \"no such stored file \\\"%s\\\"\", s1 ? s1 : \"\");\n"
"                ro_flip_die(\"range\", buf);\n"
"            }\n"
"            return xstrdup2(d);\n"
"        }\n"
"        case FLIP_AUTOMATION:\n"
"            return ro_flip_fmt(\"automation %s done\", s1 ? s1 : \"\");\n"
"        case FLIP_ACCESS_ANALYZE:\n"
"            return ro_flip_fmt(\"access control: rfid=%s nfc=%s ibutton=%s\",\n"
"                            r->last_rfid, r->last_nfc, r->last_ibutton);\n"
"        case FLIP_TERM_RUN: {\n"
"            const char *cmd = s1 ? s1 : \"\";\n"
"            if (strncmp(cmd, \"echo \", 5) == 0) return xstrdup2(cmd + 5);\n"
"            if (strcmp(cmd, \"whoami\") == 0) return xstrdup2(\"flipper\");\n"
"            if (strcmp(cmd, \"uname\") == 0) return xstrdup2(\"Linux\");\n"
"            if (strcmp(cmd, \"pwd\") == 0) return xstrdup2(\"/home/flipper\");\n"
"            if (strcmp(cmd, \"ls\") == 0) {\n"
"                StrBuf sb = {0};\n"
"                for (int i = 0; i < r->store_n; i++) {\n"
"                    if (i) sb_putc(&sb, ',');\n"
"                    sb_puts(&sb, r->store_names[i]);\n"
"                }\n"
"                return sb.buf ? sb.buf : xstrdup2(\"\");\n"
"            }\n"
"            return ro_flip_fmt(\"ran: %s\", cmd);\n"
"        }\n"
"        case FLIP_SSH_CONNECT: {\n"
"            ro_flip_set_field(&r->ssh_host, s1 ? s1 : \"\");\n"
"            return ro_flip_fmt(\"ssh:%s\", r->ssh_host);\n"
"        }\n"
"        case FLIP_SSH_RUN:\n"
"            return ro_flip_fmt(\"%s ran: %s\", r->ssh_host ? r->ssh_host : \"flipper.local\",\n"
"                            s1 ? s1 : \"\");\n"
"        case FLIP_LINUX_RUN:\n"
"            return ro_flip_fmt(\"ran linux app %s\", s1 ? s1 : \"\");\n"
"        case FLIP_COMPILE_PROGRAM: {\n"
"            const char *name = s1 ? s1 : \"\";\n"
"            size_t n = strlen(name);\n"
"            int ok = (n > 3 && strcmp(name + n - 3, \".py\") == 0) ||\n"
"                     (n > 2 && strcmp(name + n - 2, \".c\") == 0) ||\n"
"                     (n > 4 && strcmp(name + n - 4, \".cpp\") == 0) ||\n"
"                     (n > 3 && strcmp(name + n - 3, \".rs\") == 0) ||\n"
"                     (n > 3 && strcmp(name + n - 3, \".go\") == 0);\n"
"            if (!ok) {\n"
"                char buf[512];\n"
"                snprintf(buf, sizeof buf, \"cannot compile \\\"%s\\\"\", name);\n"
"                ro_flip_die(\"range\", buf);\n"
"            }\n"
"            return ro_flip_fmt(\"compiled %s\", name);\n"
"        }\n"
"        case FLIP_RUN_PROGRAM:\n"
"            return ro_flip_fmt(\"ran %s\", s1 ? s1 : \"\");\n"
"        case FLIP_WIFI_BAND_READ: return xstrdup2(r->wifi_band);\n"
"        case FLIP_WIFI_MONITOR: {\n"
"            long long clients = 2 + (long long)(ro_flip_hash(r->wifi_ssid ? r->wifi_ssid : \"\") % 3);\n"
"            return ro_flip_fmt(\"wifi traffic: %lld clients\", clients);\n"
"        }\n"
"        case FLIP_WIFI_CAPTURE: {\n"
"            ro_flip_set_field(&r->last_capture,\n"
"                ro_flip_fmt(\"wifi capture: %lld packets\",\n"
"                         100 + (long long)(ro_flip_hash(\"wifi\") % 900)));\n"
"            return xstrdup2(r->last_capture);\n"
"        }\n"
"        case FLIP_PACKET_ANALYZE:\n"
"            return ro_flip_fmt(\"packets analyzed: %s\", s1 ? s1 : \"\");\n"
"        case FLIP_ETH_CONNECT: return xstrdup2(\"eth0 1000Mbps\");\n"
"        case FLIP_NET_SCAN: return xstrdup2(\"network scan: 3 devices\");\n"
"        case FLIP_NET_MAP: return xstrdup2(\"network map: gateway + 3 devices\");\n"
"        case FLIP_NET_TRAFFIC: return xstrdup2(\"traffic: down 1200 kbps up 300 kbps\");\n"
"        case FLIP_PCAP_CAPTURE: {\n"
"            ro_flip_set_field(&r->last_capture,\n"
"                ro_flip_fmt(\"pcap: %lld packets\", 250 + (long long)(ro_flip_hash(\"pcap\") % 750)));\n"
"            return xstrdup2(r->last_capture);\n"
"        }\n"
"        case FLIP_PCAP_ANALYZE:\n"
"            return ro_flip_fmt(\"pcap analyzed: %s\", s1 ? s1 : \"\");\n"
"        case FLIP_DNS:\n"
"            return ro_flip_fmt(\"%s -> 93.184.216.34\", s1 ? s1 : \"\");\n"
"        case FLIP_DHCP:\n"
"            return ro_flip_fmt(\"dhcp on %s: pool 192.168.1.100-200\", s1 ? s1 : \"\");\n"
"        case FLIP_FIREWALL:\n"
"            return ro_flip_fmt(\"firewall: %s\", s1 ? s1 : \"\");\n"
"        case FLIP_NAT:\n"
"            return ro_flip_fmt(\"nat on %s enabled\", s1 ? s1 : \"\");\n"
"        case FLIP_ROUTE:\n"
"            return ro_flip_fmt(\"route %s via %s\", s1 ? s1 : \"\", s2 ? s2 : \"\");\n"
"        case FLIP_BRIDGE:\n"
"            return ro_flip_fmt(\"bridge %s + %s\", s1 ? s1 : \"\", s2 ? s2 : \"\");\n"
"        case FLIP_HOTSPOT: {\n"
"            ro_flip_set_field(&r->wifi_ssid, s1 ? s1 : \"\");\n"
"            ro_flip_set_field(&r->hotspot, s1 ? s1 : \"\");\n"
"            return ro_flip_fmt(\"hotspot %s\", s1 ? s1 : \"\");\n"
"        }\n"
"        case FLIP_ICS: return xstrdup2(\"internet sharing on\");\n"
"        case FLIP_VPN_CONNECT: {\n"
"            const char *kind = aux == 1 ? \"openvpn\" : aux == 2 ? \"ikev2\" : \"wireguard\";\n"
"            return ro_flip_fmt(\"%s tunnel to %s\", kind, s1 ? s1 : \"\");\n"
"        }\n"
"        case FLIP_LOADBALANCE: return xstrdup2(\"load balancing on\");\n"
"        case FLIP_FAILOVER: return xstrdup2(\"network failover armed\");\n"
"        case FLIP_SEGMENT:\n"
"            return ro_flip_fmt(\"segment %s isolated\", s1 ? s1 : \"\");\n"
"        case FLIP_INTRUSION: return xstrdup2(\"intrusion monitor: quiet\");\n"
"        case FLIP_DEFENSIVE: return xstrdup2(\"defensive scan: clean\");\n"
"        case FLIP_USB_NETWORK: return xstrdup2(\"usb networking on\");\n"
"        case FLIP_USB_SERIAL_OPEN: return xstrdup2(\"usbserial0\");\n"
"        case FLIP_USB_SERIAL_SEND:\n"
"            return ro_flip_fmt(\"sent %d chars\", (int)strlen(s1 ? s1 : \"\"));\n"
"        case FLIP_USB_STORAGE:\n"
"            return ro_flip_fmt(\"usb storage emulated: %s\", s1 ? s1 : \"\");\n"
"        case FLIP_M2: return xstrdup2(\"m2: nvme slot present\");\n"
"        case FLIP_SDR: return xstrdup2(\"sdr spectrum: quiet\");\n"
"        case FLIP_CELLULAR: return xstrdup2(\"5g connected\");\n"
"        case FLIP_SATELLITE: return xstrdup2(\"satellite link up\");\n"
"        case FLIP_NVME: return xstrdup2(\"nvme mounted\");\n"
"        case FLIP_AI_ACCEL:\n"
"            return ro_flip_fmt(\"ai task %s done\", s1 ? s1 : \"\");\n"
"        case FLIP_BUILD_LINUX: return xstrdup2(\"embedded linux image built\");\n"
"        case FLIP_DRIVER:\n"
"            return ro_flip_fmt(\"driver %s loaded\", s1 ? s1 : \"\");\n"
"        case FLIP_DESKTOP: return xstrdup2(\"desktop open\");\n"
"        case FLIP_MONITOR: return xstrdup2(\"monitor connected\");\n"
"        case FLIP_KEYBOARD: return xstrdup2(\"keyboard connected\");\n"
"        case FLIP_MOUSE: return xstrdup2(\"mouse connected\");\n"
"        case FLIP_KODI:\n"
"            return ro_flip_fmt(\"playing %s on kodi\", s1 ? s1 : \"\");\n"
"        case FLIP_PLEX:\n"
"            return ro_flip_fmt(\"playing %s on plex\", s1 ? s1 : \"\");\n"
"        default:\n"
"            return xstrdup2(\"\");\n"
"    }\n"
"}\n"
"\n"
"static int64_t ro_flip_int_value(RoFlip *r, RoEsp *ert, int op, int aux,\n"
"                              const char *s1, const char *s2, int64_t i1) {\n"
"    (void)ert; (void)aux; (void)s2;\n"
"    switch (op) {\n"
"        case FLIP_READ_FREQ: return r->subghz_freq;\n"
"        case FLIP_MEASURE_RESISTANCE: return 220 + (i1 * 37) % 500;\n"
"        case FLIP_PLAY_GAME: return (int64_t)(ro_flip_hash(s1 ? s1 : \"\") % 100);\n"
"        case FLIP_TX_COUNT: return r->tx_count;\n"
"        case FLIP_ETH_SPEED: return 1000;\n"
"        default: return 0;\n"
"    }\n"
"}\n"
"\n"
"static double ro_flip_float_value(RoFlip *r, RoEsp *ert, int op, int aux,\n"
"                               const char *s1, const char *s2, int64_t i1) {\n"
"    (void)aux; (void)s2;\n"
"    switch (op) {\n"
"        case FLIP_MEASURE_VOLTAGE: {\n"
"            if (!ert) ro_flip_die(\"state\", \"no GPIO state for voltage measurement\");\n"
"            ro_esp_pin_check(ert, i1);\n"
"            return ert->analog[i1] / 1000.0;\n"
"        }\n"
"        case FLIP_SENSOR_READ: {\n"
"            const char *name = s1 ? s1 : \"\";\n"
"            if (strcmp(name, \"temperature\") == 0) return 23.5;\n"
"            if (strcmp(name, \"humidity\") == 0) return 41.0;\n"
"            if (strcmp(name, \"pressure\") == 0) return 1013.25;\n"
"            if (strcmp(name, \"co2\") == 0) return 618.0;\n"
"            if (strcmp(name, \"light\") == 0) return 300.0;\n"
"            return 20.0 + (double)(ro_flip_hash(name) % 100) / 10.0;\n"
"        }\n"
"        case FLIP_POWER: return r->power_w;\n"
"        default: return 0.0;\n"
"    }\n"
"}\n"
"\n"
"static int ro_flip_bool_value(RoFlip *r, RoEsp *ert, int op, int aux,\n"
"                           const char *s1, const char *s2, int64_t i1) {\n"
"    (void)ert; (void)aux; (void)s2; (void)i1;\n"
"    switch (op) {\n"
"        case FLIP_TEST_GARAGE: return ro_flip_signal_known(s1, 0);\n"
"        case FLIP_TEST_GATE: return ro_flip_signal_known(s1, 1);\n"
"        case FLIP_ACCESS_TEST:\n"
"            return s1 && (strcmp(s1, r->last_rfid) == 0 ||\n"
"                          strcmp(s1, r->last_nfc) == 0 ||\n"
"                          strcmp(s1, r->last_ibutton) == 0);\n"
"        case FLIP_WIFI_CONNECT:\n"
"            if (s1 && s1[0]) {\n"
"                ro_flip_set_field(&r->wifi_ssid, s1);\n"
"                return 1;\n"
"            }\n"
"            return 0;\n"
"        case FLIP_PACKET_INJECT:\n"
"            r->tx_count++;\n"
"            return 1;\n"
"        default: return 0;\n"
"    }\n"
"}\n"
"\n"
"static void *ro_flip_make_list(const char **items, int n) {\n"
"    struct RoFlipStrList *a = xmalloc(sizeof(struct RoFlipStrList));\n"
"    a->count = n;\n"
"    a->cap = n;\n"
"    a->refcount = 1;\n"
"    a->elems = xmalloc(sizeof(char *) * (size_t)(n ? n : 1));\n"
"    for (int i = 0; i < n; i++) a->elems[i] = ro_str_box_take(xstrdup2(items[i]));\n"
"    return a;\n"
"}\n"
"\n"
"static void *ro_flip_list_values(RoFlip *r, int op) {\n"
"    switch (op) {\n"
"        case FLIP_BLE_SCAN: {\n"
"            const char *items[] = {\"FLIPPER-TEST\", \"Desk Speaker\", \"Smart Watch\"};\n"
"            return ro_flip_make_list(items, 3);\n"
"        }\n"
"        case FLIP_WIFI_SCAN: {\n"
"            const char *items[] = {\"HomeNet-5G\", \"CafeWiFi\", \"FlipperLab\"};\n"
"            return ro_flip_make_list(items, 3);\n"
"        }\n"
"        case FLIP_NET_DISCOVER: {\n"
"            const char *items[] = {\"gateway\", \"printer\", \"laptop\"};\n"
"            return ro_flip_make_list(items, 3);\n"
"        }\n"
"        case FLIP_PORT_SCAN: {\n"
"            const char *items[] = {\"22\", \"80\", \"443\"};\n"
"            return ro_flip_make_list(items, 3);\n"
"        }\n"
"        case FLIP_SERVICE_DETECT: {\n"
"            const char *items[] = {\"ssh\", \"http\", \"https\"};\n"
"            return ro_flip_make_list(items, 3);\n"
"        }\n"
"        case FLIP_STORAGE_LIST: {\n"
"            struct RoFlipStrList *a = xmalloc(sizeof(struct RoFlipStrList));\n"
"            a->count = r->store_n;\n"
"            a->cap = r->store_n;\n"
"            a->refcount = 1;\n"
"            a->elems = xmalloc(sizeof(char *) * (size_t)(r->store_n ? r->store_n : 1));\n"
"            for (int i = 0; i < r->store_n; i++)\n"
"                a->elems[i] = ro_str_box_take(xstrdup2(r->store_names[i]));\n"
"            return a;\n"
"        }\n"
"        default: return ro_flip_make_list(NULL, 0);\n"
"    }\n"
"}\n"
"\n"
"static void ro_flip_act(RoFlip *r, RoEsp *ert, int op, int aux,\n"
"                     const char *s1, const char *s2, int64_t i1) {\n"
"    (void)ert; (void)aux; (void)s2;\n"
"    switch (op) {\n"
"        case FLIP_REPLAY_SUBGHZ:\n"
"            if (!ro_flip_signal_known(s1, 1) && !ro_flip_signal_known(s1, 0)) {\n"
"                char buf[512];\n"
"                snprintf(buf, sizeof buf, \"unknown subghz signal \\\"%s\\\"\", s1 ? s1 : \"\");\n"
"                ro_flip_die(\"state\", buf);\n"
"            }\n"
"            if (!ro_flip_signal_known(s1, 0))\n"
"                ro_flip_die(\"state\", \"subghz replay needs a CAME or Keeloq signal\");\n"
"            r->tx_count++;\n"
"            break;\n"
"        case FLIP_SET_FREQ:\n"
"            if (i1 < 300000000 || i1 > 928000000) {\n"
"                char buf[256];\n"
"                snprintf(buf, sizeof buf, \"subghz frequency %lld is out of range (300000000-928000000)\",\n"
"                         (long long)i1);\n"
"                ro_flip_die(\"range\", buf);\n"
"            }\n"
"            r->subghz_freq = i1;\n"
"            break;\n"
"        case FLIP_EMULATE_RFID: ro_flip_set_field(&r->last_rfid, s1 ? s1 : \"\"); r->tx_count++; break;\n"
"        case FLIP_EMULATE_NFC: ro_flip_set_field(&r->last_nfc, s1 ? s1 : \"\"); r->tx_count++; break;\n"
"        case FLIP_EMULATE_IBUTTON: ro_flip_set_field(&r->last_ibutton, s1 ? s1 : \"\"); r->tx_count++; break;\n"
"        case FLIP_WRITE_RFID: ro_flip_set_field(&r->last_rfid, s1 ? s1 : \"\"); break;\n"
"        case FLIP_WRITE_NFC: ro_flip_set_field(&r->last_nfc, s1 ? s1 : \"\"); break;\n"
"        case FLIP_IR_TV: r->tx_count++; break;\n"
"        case FLIP_IR_AC:\n"
"            if (i1 < 16 || i1 > 30) {\n"
"                char buf[256];\n"
"                snprintf(buf, sizeof buf, \"air conditioner temperature %lld is out of range (16-30)\",\n"
"                         (long long)i1);\n"
"                ro_flip_die(\"range\", buf);\n"
"            }\n"
"            r->tx_count++;\n"
"            break;\n"
"        case FLIP_USB_KEYBOARD: r->tx_count++; break;\n"
"        case FLIP_BLE_CONNECT: ro_flip_set_field(&r->bt_device, s1 ? s1 : \"\"); break;\n"
"        case FLIP_BLE_SEND: ro_flip_set_field(&r->last_ble, s1 ? s1 : \"\"); r->tx_count++; break;\n"
"        case FLIP_STORAGE_SAVE: ro_flip_store_set(r, s2 ? s2 : \"\", s1 ? s1 : \"\"); break;\n"
"        case FLIP_STORAGE_DELETE: ro_flip_store_delete(r, s1 ? s1 : \"\"); break;\n"
"        case FLIP_TERM_OPEN: r->terminal_open = 1; break;\n"
"        case FLIP_WRITE_PROGRAM: ro_flip_store_set(r, s1 ? s1 : \"\", s2 ? s2 : \"\"); break;\n"
"        case FLIP_WIFI_BAND_SET: ro_flip_set_field(&r->wifi_band, s1 ? s1 : \"\"); break;\n"
"        case FLIP_GATEWAY_SET: ro_flip_set_field(&r->gateway, s1 ? s1 : \"\"); break;\n"
"        case FLIP_INSTALL_FIRMWARE: ro_flip_set_field(&r->firmware, s1 ? s1 : \"\"); break;\n"
"        default: break;\n"
"    }\n"
"}\n"
"\n"
"\n"
"static char *ro_flip_report(RoFlip *r, RoEsp *ert, int op, int aux,\n"
"                            const char *s1, const char *s2, int64_t i1) {\n"
"    char *raw = ro_flip_report_raw(r, ert, op, aux, s1, s2, i1);\n"
"    return ro_str_box_take(raw);\n"
"}\n"
;

static const char EM_REGEX_PRELUDE[] =
"/* Regex import (PCRE2 via dlopen). Dies mirror the interpreter. */\n"
"#include <dlfcn.h>\n"
"typedef struct RoStrList { char **items; int64_t count; } RoStrList;\n"
"static _Noreturn void ro_regex_die(const char *kind, const char *msg) {\n"
"    int code = strcmp(kind, \"parse\") == 0 ? 6 : 10;\n"
"    fprintf(stderr, \"error[%s]: %s\\n\", kind, msg);\n"
"    exit(code);\n"
"}\n"
"typedef struct {\n"
"    void *handle;\n"
"    void *(*compile)(const char *, size_t, uint32_t, int *, size_t *, void *);\n"
"    int (*match)(void *, const char *, size_t, size_t, uint32_t, void *, void *);\n"
"    void *(*match_data_create)(void *, void *);\n"
"    void (*match_data_free)(void *);\n"
"    size_t *(*get_ovector)(void *);\n"
"    int (*pattern_info)(void *, uint32_t, void *);\n"
"    void (*code_free)(void *);\n"
"    int (*get_error)(int, char *, size_t);\n"
"    int (*jit_compile)(void *, int);\n"
"} RoPcre2Api;\n"
"static RoPcre2Api ro_pcre2;\n"
"static int ro_pcre2_tried;\n"
"static void ro_pcre2_load(void) {\n"
"    if (ro_pcre2_tried) return;\n"
"    ro_pcre2_tried = 1;\n"
"    static const char *cands[] = {\n"
"        \"libpcre2-8.so.0\", \"libpcre2-8.so\", \"libpcre2-8.dll\", \"pcre2-8.dll\",\n"
"        \"libpcre2-8.dylib\", \"/opt/homebrew/lib/libpcre2-8.dylib\",\n"
"        \"/usr/local/lib/libpcre2-8.dylib\", NULL\n"
"    };\n"
"    for (int i = 0; cands[i] && !ro_pcre2.handle; i++)\n"
"        ro_pcre2.handle = dlopen(cands[i], RTLD_NOW);\n"
"    if (!ro_pcre2.handle) return;\n"
"    ro_pcre2.compile = (void *(*)(const char *, size_t, uint32_t, int *, size_t *, void *))dlsym(ro_pcre2.handle, \"pcre2_compile_8\");\n"
"    ro_pcre2.match = (int (*)(void *, const char *, size_t, size_t, uint32_t, void *, void *))dlsym(ro_pcre2.handle, \"pcre2_match_8\");\n"
"    ro_pcre2.match_data_create = (void *(*)(void *, void *))dlsym(ro_pcre2.handle, \"pcre2_match_data_create_from_pattern_8\");\n"
"    ro_pcre2.match_data_free = (void (*)(void *))dlsym(ro_pcre2.handle, \"pcre2_match_data_free_8\");\n"
"    ro_pcre2.get_ovector = (size_t *(*)(void *))dlsym(ro_pcre2.handle, \"pcre2_get_ovector_pointer_8\");\n"
"    ro_pcre2.pattern_info = (int (*)(void *, uint32_t, void *))dlsym(ro_pcre2.handle, \"pcre2_pattern_info_8\");\n"
"    ro_pcre2.code_free = (void (*)(void *))dlsym(ro_pcre2.handle, \"pcre2_code_free_8\");\n"
"    ro_pcre2.get_error = (int (*)(int, char *, size_t))dlsym(ro_pcre2.handle, \"pcre2_get_error_message_8\");\n"
"    ro_pcre2.jit_compile = (int (*)(void *, int))dlsym(ro_pcre2.handle, \"pcre2_jit_compile_8\");\n"
"    if (!ro_pcre2.compile || !ro_pcre2.match || !ro_pcre2.match_data_create ||\n"
"        !ro_pcre2.match_data_free || !ro_pcre2.get_ovector || !ro_pcre2.pattern_info ||\n"
"        !ro_pcre2.code_free || !ro_pcre2.get_error)\n"
"        ro_pcre2.handle = NULL;\n"
"}\n"
"static _Thread_local char *ro_re_cache_pat;\n"
"static _Thread_local void *ro_re_cache_code;\n"
"static _Thread_local void *ro_re_cache_md;\n"
"static void *ro_regex_compile_or_die(const char *pat, void **md_out) {\n"
"    if (ro_re_cache_pat && strcmp(ro_re_cache_pat, pat) == 0) { *md_out = ro_re_cache_md; return ro_re_cache_code; }\n""    ro_pcre2_load();\n"
"    if (!ro_pcre2.handle) ro_regex_die(\"state\", \"could not load libpcre2-8\");\n"
"    int errcode = 0;\n"
"    size_t erroff = 0;\n"
"    void *code = ro_pcre2.compile(pat, (size_t)-1, 0, &errcode, &erroff, NULL);\n"
"    if (!code) {\n"
"        char buf[256];\n"
"        ro_pcre2.get_error(errcode, buf, sizeof buf);\n"
"        char msg[640];\n"
"        snprintf(msg, sizeof msg, \"invalid regular expression '%s': %s\", pat, buf);\n"
"        ro_regex_die(\"parse\", msg);\n"
"    }\n"
"    if (ro_re_cache_code) ro_pcre2.match_data_free(ro_re_cache_md);\n"
"    if (ro_re_cache_code) ro_pcre2.code_free(ro_re_cache_code);\n"
"    free(ro_re_cache_pat);\n"
"    if (ro_pcre2.jit_compile) (void)ro_pcre2.jit_compile(code, 1);\n"
"    ro_re_cache_pat = xstrdup2(pat);\n"
"    ro_re_cache_code = code;\n"
"    ro_re_cache_md = ro_pcre2.match_data_create(code, NULL);\n"
"    *md_out = ro_re_cache_md;\n"
"    return code;\n"
"}\n"
"static _Bool ro_regex_match(const char *text, const char *pat, const char *file, int line) {\n"
"    (void)file; (void)line;\n"
"    void *md = NULL;\n"
"    void *code = ro_regex_compile_or_die(pat, &md);\n"
"    int rc = ro_pcre2.match(code, text, strlen(text), 0, 0, md, NULL);\n"

"    return rc >= 0;\n"
"}\n"
"static RoStrList ro_strlist_push(RoStrList *l, int64_t *cap, char *boxed) {\n"
"    if (l->count >= *cap) {\n"
"        *cap = *cap ? *cap * 2 : 8;\n"
"        l->items = xrealloc(l->items, sizeof(char *) * (size_t)*cap);\n"
"    }\n"
"    l->items[l->count++] = boxed;\n"
"    return *l;\n"
"}\n"
"static RoStrList ro_regex_find(const char *text, const char *pat, const char *file, int line) {\n"
"    (void)file; (void)line;\n"
"    void *md = NULL;\n"
"    void *code = ro_regex_compile_or_die(pat, &md);\n"
"    RoStrList l; l.items = NULL; l.count = 0;\n"
"    int64_t cap = 0;\n"
"    size_t textlen = strlen(text);\n"
"    size_t offset = 0;\n"
"    for (;;) {\n"
"        int rc = ro_pcre2.match(code, text, textlen, offset, 0, md, NULL);\n"
"        if (rc < 0) break;\n"
"        size_t *ov = ro_pcre2.get_ovector(md);\n"
"        size_t s0 = ov[0], e0 = ov[1];\n"
"        ro_strlist_push(&l, &cap, ro_str_box_n(text + s0, e0 - s0));\n"
"        if (e0 > s0) offset = e0;\n"
"        else { if (offset >= textlen) break; offset++; }\n"
"    }\n"

"    return l;\n"
"}\n"
"static RoStrList ro_regex_groups(const char *text, const char *pat, const char *file, int line) {\n"
"    (void)file; (void)line;\n"
"    void *md = NULL;\n"
"    void *code = ro_regex_compile_or_die(pat, &md);\n"
"    RoStrList l; l.items = NULL; l.count = 0;\n"
"    int64_t cap = 0;\n"
"    uint32_t ncap = 0;\n"
"    ro_pcre2.pattern_info(code, 4, &ncap);\n"
"    size_t total = (size_t)ncap + 1;\n"
"    if (total > 16) total = 16;\n"
"    size_t textlen = strlen(text);\n"
"    int rc = ro_pcre2.match(code, text, textlen, 0, 0, md, NULL);\n"
"    if (rc >= 0) {\n"
"        size_t *ov = ro_pcre2.get_ovector(md);\n"
"        for (size_t i = 0; i < total; i++) {\n"
"            char *part;\n"
"            if (ov[2 * i] == (size_t)-1) { part = ro_str_box(\"\"); }\n"
"            else {\n"
"                size_t len = ov[2 * i + 1] - ov[2 * i];\n"
"                part = ro_str_box_n(text + ov[2 * i], len);\n"
"            }\n"
"            ro_strlist_push(&l, &cap, part);\n"
"        }\n"
"    }\n"

"    return l;\n"
"}\n"
"\n";

static const char EM_UUID_PRELUDE[] =
"/* UUID import: random RFC 4122 version-4 UUIDs as text. */\n"
"#include <time.h>\n"
"#include <fcntl.h>\n"
"static char *ro_make_uuid(void) {\n"
"    unsigned char b[16];\n"
"    int got = 0;\n"
"    static int ro_urandom_fd = -2;\n"
"    /* Batched entropy pool: a read syscall per UUID dominated the\n"
"     * cost (~1us); refill 8KB at a time and serve from memory. */\n"
"    static _Thread_local unsigned char ro_uuid_pool[8192];\n"
"    static _Thread_local int ro_uuid_pool_pos = 8192;\n"
"    if (ro_urandom_fd == -2) ro_urandom_fd = open(\"/dev/urandom\", O_RDONLY);\n"
"    if (ro_urandom_fd >= 0) {\n"
"        if (ro_uuid_pool_pos > 8192 - 16) {\n"
"            size_t off = 0;\n"
"            while (off < sizeof ro_uuid_pool) { ssize_t gr = read(ro_urandom_fd, ro_uuid_pool + off, sizeof ro_uuid_pool - off); if (gr <= 0) break; off += (size_t)gr; }\n"
"            ro_uuid_pool_pos = 0;\n"
"            if (off < 16) ro_uuid_pool_pos = 8192;\n"
"        }\n"
"        if (ro_uuid_pool_pos <= 8192 - 16) { memcpy(b, ro_uuid_pool + ro_uuid_pool_pos, 16); ro_uuid_pool_pos += 16; got = 1; }\n"
"    }\n"
"    if (!got) {\n"
"        static uint64_t ctr = 0;\n"
"        uint64_t x = (uint64_t)time(NULL) * 2654435761ULL ^\n"
"                     (uint64_t)(unsigned long)getpid() * 40503ULL ^\n"
"                     (++ctr) * 0x9E3779B97F4A7C15ULL;\n"
"        for (int i = 0; i < 16; i++) {\n"
"            x ^= x << 13; x ^= x >> 7; x ^= x << 17;\n"
"            b[i] = (unsigned char)(x >> 32);\n"
"        }\n"
"    }\n"
"    b[6] = (unsigned char)((b[6] & 0x0f) | 0x40);\n"
"    b[8] = (unsigned char)((b[8] & 0x3f) | 0x80);\n"
"    /* Manual hex encode straight into the box (snprintf with 16\n"
"     * conversions cost more than the entropy read it feeds on). */\n"
"    static const char ro_hexd[] = \"0123456789abcdef\";\n"
"    RoStrHdr *hb = xmalloc(sizeof(RoStrHdr) + 37);\n"
"    hb->refcount = 1; hb->len = 36; hb->cap = 36; hb->cplen = 36;\n"
"    char *buf = hb->data;\n"
"    for (int i = 0, o = 0; i < 16; i++) {\n"
"        if (i == 4 || i == 6 || i == 8 || i == 10) buf[o++] = '-';\n"
"        buf[o++] = ro_hexd[b[i] >> 4]; buf[o++] = ro_hexd[b[i] & 15];\n"
"    }\n"
"    buf[36] = 0;\n"
"    return buf;\n"
"}\n"
"\n";

/* catch_error import (SPEC 10.29): signal guard installed by
 * catch_error(main); and removed by end_catch(main);. Emitted only
 * when the import is present, so other programs' C is unchanged. */
static const char EM_CATCH_PRELUDE[] =
"/* catch_error import: hard-fault guard for the catch_error(main); region. */\n"
"#include <signal.h>\n"
"static void ro_catch_handler(int sig) {\n"
"    const char *cat = sig == SIGFPE ? \"divzero\" : sig == SIGSEGV ? \"memory\" : sig == SIGABRT ? \"assert\" : \"unknown\";\n"
"    const char *what = sig == SIGFPE ? \"arithmetic fault (division by zero)\" : sig == SIGSEGV ? \"invalid memory access (null dereference or corrupted pointer)\" : sig == SIGABRT ? \"program aborted (a library called abort())\" : \"illegal instruction (internal compiler/runtime fault)\";\n"
"    char buf[384];\n"
"    int n = snprintf(buf, sizeof buf, \"error[catch_error:%s]: %s (signal %d, caught by catch_error(main);)\\n\", cat, what, sig);\n"
"    if (n > 0) { ssize_t wr = write(2, buf, (size_t)n); (void)wr; }\n"
"    _exit(128 + sig);\n"
"}\n"
"static void (*ro_catch_old[4])(int);\n"
"static const int ro_catch_sigs[4] = { SIGFPE, SIGSEGV, SIGABRT, SIGILL };\n"
"static void ro_catch_begin(void) { for (int i = 0; i < 4; i++) ro_catch_old[i] = signal(ro_catch_sigs[i], ro_catch_handler); }\n"
"static void ro_catch_end(void) { for (int i = 0; i < 4; i++) if (ro_catch_old[i]) signal(ro_catch_sigs[i], ro_catch_old[i]); }\n"
"\n";

static const char EM_COMPRESS_PRELUDE[] =
"/* Compress import (zlib via dlopen; base64-wrapped text). */\n"
"#include <dlfcn.h>\n"
"static _Noreturn void ro_comp_die(const char *kind, const char *msg) {\n"
"    int code = strcmp(kind, \"parse\") == 0 ? 6 : 10;\n"
"    fprintf(stderr, \"error[%s]: %s\\n\", kind, msg);\n"
"    exit(code);\n"
"}\n"
"typedef struct {\n"
"    void *handle;\n"
"    unsigned long (*bound)(unsigned long);\n"
"    int (*gz_compress2)(unsigned char *, unsigned long *, const unsigned char *, unsigned long, int);\n"
"    int (*gz_uncompress)(unsigned char *, unsigned long *, const unsigned char *, unsigned long);\n"
"} RoCompApi;\n"
"static RoCompApi ro_comp;\n"
"static int ro_comp_tried;\n"
"static void ro_comp_load(void) {\n"
"    if (ro_comp_tried) return;\n"
"    ro_comp_tried = 1;\n"
"    static const char *cands[] = {\n"
"        \"libz.so.1\", \"libz.so\", \"zlib1.dll\", \"zlib.dll\",\n"
"        \"libz.dylib\", \"/opt/homebrew/lib/libz.dylib\", \"/usr/local/lib/libz.dylib\", NULL\n"
"    };\n"
"    for (int i = 0; cands[i] && !ro_comp.handle; i++)\n"
"        ro_comp.handle = dlopen(cands[i], RTLD_NOW);\n"
"    if (!ro_comp.handle) return;\n"
"    ro_comp.bound = (unsigned long (*)(unsigned long))dlsym(ro_comp.handle, \"compressBound\");\n"
"    ro_comp.gz_compress2 = (int (*)(unsigned char *, unsigned long *, const unsigned char *, unsigned long, int))dlsym(ro_comp.handle, \"compress2\");\n"
"    ro_comp.gz_uncompress = (int (*)(unsigned char *, unsigned long *, const unsigned char *, unsigned long))dlsym(ro_comp.handle, \"uncompress\");\n"
"    if (!ro_comp.bound || !ro_comp.gz_compress2 || !ro_comp.gz_uncompress) ro_comp.handle = NULL;\n"
"}\n"
"static const char ro_b64_alpha[] = \"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/\";\n"
"static char *ro_b64_encode(const unsigned char *in, size_t len) {\n"
"    size_t oplen = ((len + 2) / 3) * 4;\n"
"    char *out = xmalloc(oplen + 1);\n"
"    size_t o = 0;\n"
"    for (size_t i = 0; i < len; i += 3) {\n"
"        size_t rem = len - i;\n"
"        unsigned v = (unsigned)in[i] << 16 | (rem > 1 ? (unsigned)in[i + 1] << 8 : 0) | (rem > 2 ? (unsigned)in[i + 2] : 0);\n"
"        out[o++] = ro_b64_alpha[(v >> 18) & 63];\n"
"        out[o++] = ro_b64_alpha[(v >> 12) & 63];\n"
"        out[o++] = rem > 1 ? ro_b64_alpha[(v >> 6) & 63] : '=';\n"
"        out[o++] = rem > 2 ? ro_b64_alpha[v & 63] : '=';\n"
"    }\n"
"    out[o] = '\\0';\n"
"    return out;\n"
"}\n"
"static int ro_b64_val(int c) {\n"
"    if (c >= 'A' && c <= 'Z') return c - 'A';\n"
"    if (c >= 'a' && c <= 'z') return c - 'a' + 26;\n"
"    if (c >= '0' && c <= '9') return c - '0' + 52;\n"
"    if (c == '+') return 62;\n"
"    if (c == '/') return 63;\n"
"    return -1;\n"
"}\n"
"static unsigned char *ro_b64_decode(const char *s, size_t *out_len, int *ok) {\n"
"    *ok = 0;\n"
"    size_t len = strlen(s);\n"
"    if (len % 4 != 0) return NULL;\n"
"    size_t pad = 0;\n"
"    if (len >= 1 && s[len - 1] == '=') pad++;\n"
"    if (len >= 2 && s[len - 2] == '=') pad++;\n"
"    unsigned char *out = xmalloc((len / 4) * 3 + 1);\n"
"    size_t o = 0;\n"
"    for (size_t i = 0; i < len; i += 4) {\n"
"        int v[4];\n"
"        for (int j = 0; j < 4; j++) {\n"
"            char c = s[i + j];\n"
"            if (c == '=') v[j] = 0;\n"
"            else {\n"
"                v[j] = ro_b64_val((unsigned char)c);\n"
"                if (v[j] < 0) { free(out); return NULL; }\n"
"            }\n"
"        }\n"
"        unsigned triple = (unsigned)(v[0] << 18 | v[1] << 12 | v[2] << 6 | v[3]);\n"
"        out[o++] = (unsigned char)(triple >> 16);\n"
"        out[o++] = (unsigned char)(triple >> 8);\n"
"        out[o++] = (unsigned char)triple;\n"
"    }\n"
"    o -= pad;\n"
"    *out_len = o;\n"
"    *ok = 1;\n"
"    return out;\n"
"}\n"
"static char *ro_compressed(const char *input) {\n"
"    ro_comp_load();\n"
"    if (!ro_comp.handle) ro_comp_die(\"state\", \"could not load libz\");\n"
"    unsigned long inlen = (unsigned long)strlen(input);\n"
"    unsigned long bound = ro_comp.bound(inlen);\n"
"    unsigned char *dest = xmalloc(bound ? bound : 1);\n"
"    unsigned long destlen = bound;\n"
"    int rc = ro_comp.gz_compress2(dest, &destlen, (const unsigned char *)input, inlen, -1);\n"
"    if (rc != 0) { free(dest); ro_comp_die(\"state\", \"compression failed\"); }\n"
"    char *enc = ro_b64_encode(dest, destlen);\n"
"    free(dest);\n"
"    return ro_str_box_take(enc);\n"
"}\n"
"static char *ro_decompressed(const char *input) {\n"
"    ro_comp_load();\n"
"    if (!ro_comp.handle) ro_comp_die(\"state\", \"could not load libz\");\n"
"    size_t inlen = 0;\n"
"    int ok = 0;\n"
"    unsigned char *raw = ro_b64_decode(input, &inlen, &ok);\n"
"    if (!ok) ro_comp_die(\"parse\", \"invalid base64 data\");\n"
"    /* Inflate directly into the result box (was: scratch buffer +\n"
"     * a second copy into the box). One allocation in the common case. */\n"
"    size_t cap = inlen * 16 + 8192;\n"
"    RoStrHdr *h = xmalloc(sizeof(RoStrHdr) + cap + 1);\n"
"    h->refcount = 1; h->cap = (int64_t)cap; h->cplen = -1;\n"
"    unsigned long outlen = 0;\n"
"    int rc = -5;\n"
"    while (cap <= (size_t)64 * 1024 * 1024) {\n"
"        outlen = (unsigned long)cap;\n"
"        rc = ro_comp.gz_uncompress(h->data, &outlen, raw, (unsigned long)inlen);\n"
"        if (rc == -5) { cap *= 2; if (cap > (size_t)64 * 1024 * 1024) break; h = xrealloc(h, sizeof(RoStrHdr) + cap + 1); h->cap = (int64_t)cap; continue; }\n"
"        break;\n"
"    }\n"
"    free(raw);\n"
"    if (rc != 0) { free(h); ro_comp_die(\"parse\", \"corrupt compressed data\"); }\n"
"    h->len = (int64_t)outlen;\n"
"    h->data[outlen] = 0;\n"
"    return h->data;\n"
"}\n"
"\n";

static const char EM_HTTP_PRELUDE[] =
"/* HTTP import (libcurl via dlopen). Dies mirror the interpreter. */\n"
"#include <dlfcn.h>\n"
"#include <sys/socket.h>\n"
"#include <sys/time.h>\n"
"#include <netdb.h>\n"
"#include <arpa/inet.h>\n"
"#include <unistd.h>\n"
"static _Noreturn void ro_http_die(const char *kind, const char *msg) {\n"
"    int code = strcmp(kind, \"network\") == 0 ? 8 : 10;\n"
"    fprintf(stderr, \"error[%s]: %s\\n\", kind, msg);\n"
"    exit(code);\n"
"}\n"
"typedef struct {\n"
"    void *handle;\n"
"    void *(*easy_init)(void);\n"
"    int (*easy_setopt)(void *, int, ...);\n"
"    int (*easy_perform)(void *);\n"
"    int (*easy_getinfo)(void *, int, ...);\n"
"    void (*easy_cleanup)(void *);\n"
"    void (*easy_reset)(void *);\n"
"    void *(*slist_append)(void *, const char *);\n"
"    void (*slist_free_all)(void *);\n"
"} RoHttpApi;\n"
"static RoHttpApi ro_http;\n"
"static int ro_http_tried;\n"
"static void ro_http_load(void) {\n"
"    if (ro_http_tried) return;\n"
"    ro_http_tried = 1;\n"
"    static const char *cands[] = {\n"
"        \"libcurl.so.4\", \"libcurl.so\", \"libcurl.dll\", \"curl.dll\",\n"
"        \"/opt/homebrew/lib/libcurl.dylib\", \"/usr/local/lib/libcurl.dylib\", \"libcurl.dylib\", NULL\n"
"    };\n"
"    for (int i = 0; cands[i] && !ro_http.handle; i++)\n"
"        ro_http.handle = dlopen(cands[i], RTLD_NOW);\n"
"    if (!ro_http.handle) return;\n"
"    ro_http.easy_init = (void *(*)(void))dlsym(ro_http.handle, \"curl_easy_init\");\n"
"    ro_http.easy_setopt = (int (*)(void *, int, ...))dlsym(ro_http.handle, \"curl_easy_setopt\");\n"
"    ro_http.easy_perform = (int (*)(void *))dlsym(ro_http.handle, \"curl_easy_perform\");\n"
"    ro_http.easy_getinfo = (int (*)(void *, int, ...))dlsym(ro_http.handle, \"curl_easy_getinfo\");\n"
"    ro_http.easy_cleanup = (void (*)(void *))dlsym(ro_http.handle, \"curl_easy_cleanup\");\n"
"    ro_http.easy_reset = (void (*)(void *))dlsym(ro_http.handle, \"curl_easy_reset\");\n"
"    ro_http.slist_append = (void *(*)(void *, const char *))dlsym(ro_http.handle, \"curl_slist_append\");\n"
"    ro_http.slist_free_all = (void (*)(void *))dlsym(ro_http.handle, \"curl_slist_free_all\");\n"
"    if (!ro_http.easy_init || !ro_http.easy_setopt || !ro_http.easy_perform || !ro_http.easy_getinfo || !ro_http.easy_cleanup)\n"
"        ro_http.handle = NULL;\n"
"}\n"
"static size_t ro_http_write_cb(void *ptr, size_t size, size_t nmemb, void *ud) {\n"
"    StrBuf *sb = (StrBuf *)ud;\n"
"    size_t total = size * nmemb;\n"
"    sb_putn(sb, (const char *)ptr, total);\n"
"    return total;\n"
"}\n"
"#define RO_CURLOPT_URL 10002\n"
"#define RO_CURLOPT_WRITEDATA 10001\n"
"#define RO_CURLOPT_WRITEFUNCTION 20011\n"
"#define RO_CURLOPT_ERRORBUFFER 10010\n"
"#define RO_CURLOPT_FOLLOWLOCATION 52\n"
"#define RO_CURLOPT_TIMEOUT 13\n"
"#define RO_CURLOPT_POST 47\n"
"#define RO_CURLOPT_POSTFIELDS 10015\n"
"#define RO_CURLOPT_CUSTOMREQUEST 10036\n"
"#define RO_CURLOPT_HTTPHEADER 10023\n"
"#define RO_CURLOPT_HEADERFUNCTION 20079\n"
"#define RO_CURLOPT_HEADERDATA 10029\n"
"#define RO_CURLOPT_NOBODY 44\n"
"#define RO_CURLOPT_POSTFIELDSIZE 60\n"
"#define RO_CURLINFO_RESPONSE_CODE 2097154\n"
"#define RO_CURLINFO_EFFECTIVE_URL 1048577\n"
"/* Raw-socket GET fast path for plain http:// URLs: one reused\n"
" * connection per thread, buffered reads, Content-Length and chunked\n"
" * bodies, up to 10 redirects. ANY anomaly (parse, connect, protocol)\n"
" * falls back to the libcurl path below untouched -- including error\n"
" * messages, which tests compare byte-for-byte with the interpreter\n"
" * (also libcurl). POST and non-http schemes always use libcurl. */\n"
"typedef struct { int fd; char *buf; size_t len, cap, pos; char key[256]; } RoHttpConn;\n"
"static _Thread_local RoHttpConn ro_http_conn;\n"
"static int ro_http_fill(RoHttpConn *c) {\n"
"    if (c->pos > 0 && c->len > c->pos) { memmove(c->buf, c->buf + c->pos, c->len - c->pos); c->len -= c->pos; c->pos = 0; }\n"
"    else { c->len = 0; c->pos = 0; }\n"
"    if (c->len + 8192 > c->cap) { c->cap = (c->len + 8192) * 2; c->buf = xrealloc(c->buf, c->cap); }\n"
"    ssize_t n = recv(c->fd, c->buf + c->len, c->cap - c->len, 0);\n"
"    if (n <= 0) return -1;\n"
"    c->len += (size_t)n;\n"
"    return 0;\n"
"}\n"
"static void ro_http_conn_close(RoHttpConn *c) {\n"
"    if (c->fd >= 0) close(c->fd);\n"
"    c->fd = -1; c->len = c->pos = 0; c->key[0] = 0;\n"
"}\n"
"static int ro_http_raw_get(const char *url0, StrBuf *body, long *code_out) {\n"
"    char urlbuf[2048];\n"
"    const char *url = url0;\n"
"    RoHttpConn *c = &ro_http_conn;\n"
"    if (c->fd < 0) { c->fd = -1; c->buf = NULL; c->len = c->cap = c->pos = 0; c->key[0] = 0; }\n"
"    for (int redirects = 0; redirects <= 10; redirects++) {\n"
"        if (strlen(url) >= sizeof urlbuf) return 0;\n"
"        strcpy(urlbuf, url);\n"
"        url = urlbuf;\n"
"        if (strncmp(url, \"http://\", 7) != 0) return 0;\n"
"        const char *hp = url + 7;\n"
"        const char *slash = strchr(hp, '/');\n"
"        const char *path = slash ? slash : \"/\";\n"
"        size_t hplen = slash ? (size_t)(slash - hp) : strlen(hp);\n"
"        if (hplen == 0 || hplen >= sizeof c->key || memchr(hp, '@', hplen) || memchr(hp, ' ', hplen)) return 0;\n"
"        char hostport[256];\n"
"        memcpy(hostport, hp, hplen); hostport[hplen] = 0;\n"
"        /* split host/port (bracketed IPv6 tolerated) */\n"
"        char hostname[256]; const char *portstr = \"80\";\n"
"        if (hostport[0] == '[') { const char *cb = strchr(hostport, ']'); if (!cb) return 0; size_t hl = (size_t)(cb - hostport - 1); if (hl >= sizeof hostname) return 0; memcpy(hostname, hostport + 1, hl); hostname[hl] = 0; if (cb[1] == ':') portstr = cb + 2; else if (cb[1]) return 0; }\n"
"        else { char *colon = strrchr(hostport, ':'); if (colon) { *colon = 0; portstr = colon + 1; } if (strlen(hostport) >= sizeof hostname) return 0; strcpy(hostname, hostport); }\n"
"        if (strcmp(c->key, hostport) != 0 || c->fd < 0) {\n"
"            ro_http_conn_close(c);\n"
"            struct addrinfo hints; memset(&hints, 0, sizeof hints); hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_STREAM;\n"
"            struct addrinfo *res = NULL;\n"
"            if (getaddrinfo(hostname, portstr, &hints, &res) != 0) return 0;\n"
"            int fd = -1;\n"
"            for (struct addrinfo *ai = res; ai; ai = ai->ai_next) { fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol); if (fd < 0) continue; struct timeval tv; tv.tv_sec = 30; tv.tv_usec = 0; setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv); setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv); if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break; close(fd); fd = -1; }\n"
"            freeaddrinfo(res);\n"
"            if (fd < 0) return 0;\n"
"            c->fd = fd; c->len = c->pos = 0; strcpy(c->key, hostport);\n"
"        }\n"
"        /* send request (path may contain spaces only via %XX in source URLs) */\n"
"        char reqbuf[3072];\n"
"        int reqlen = snprintf(reqbuf, sizeof reqbuf, \"GET %s HTTP/1.1\\r\\nHost: %s\\r\\nAccept: */*\\r\\nConnection: keep-alive\\r\\n\\r\\n\", path, hostport);\n"
"        if (reqlen <= 0 || (size_t)reqlen >= sizeof reqbuf) { ro_http_conn_close(c); return 0; }\n"
"        {\n"
"            int off = 0;\n"
"            while (off < reqlen) { ssize_t w = send(c->fd, reqbuf + off, (size_t)(reqlen - off), 0); if (w <= 0) { ro_http_conn_close(c); return 0; } off += (int)w; }\n"
"        }\n"
"        /* read headers */\n"
"        size_t hend = 0;\n"
"        for (;;) {\n"
"            if (c->len - c->pos >= 4) {\n"
"                for (size_t i = c->pos; i + 3 < c->len; i++) if (!memcmp(c->buf + i, \"\\r\\n\\r\\n\", 4)) { hend = i + 4; break; }\n"
"                if (hend) break;\n"
"            }\n"
"            if (ro_http_fill(c) != 0) { ro_http_conn_close(c); return 0; }\n"
"        }\n"
"        long code = 0;\n"
"        {\n"
"            const char *sp = memchr(c->buf + c->pos, ' ', hend - c->pos);\n"
"            if (!sp) { ro_http_conn_close(c); return 0; }\n"
"            code = strtol(sp + 1, NULL, 10);\n"
"        }\n"
"        long clen = -1; int chunked = 0; int conn_close = 0;\n"
"        char location[1024]; location[0] = 0;\n"
"        {\n"
"            const char *p = c->buf + c->pos;\n"
"            const char *e = c->buf + hend;\n"
"            while (p < e) {\n"
"                const char *le = p;\n"
"                while (le + 1 < e && !(le[0] == '\\r' && le[1] == '\\n')) le++;\n"
"                size_t ll = (size_t)(le - p);\n"
"                if (ll > 10 && !strncasecmp(p, \"Content-Length:\", 15)) clen = strtol(p + 15, NULL, 10);\n"
"                else if (ll > 17 && !strncasecmp(p, \"Transfer-Encoding:\", 18)) { const char *t = p + 18; while (t < le && (*t == ' ' || *t == '\\t')) t++; if ((size_t)(le - t) >= 7 && !strncasecmp(t, \"chunked\", 7)) chunked = 1; }\n"
"                else if (ll > 9 && !strncasecmp(p, \"Location:\", 9)) { const char *t = p + 9; while (t < le && (*t == ' ' || *t == '\\t')) t++; size_t tl = (size_t)(le - t); if (tl >= sizeof location) tl = sizeof location - 1; memcpy(location, t, tl); location[tl] = 0; }\n"
"                else if (ll > 10 && !strncasecmp(p, \"Connection:\", 11)) { if (strcasestr(p, \"close\")) conn_close = 1; }\n"
"                p = le + 2;\n"
"            }\n"
"            /* HTTP/1.0 without keep-alive also closes */\n"
"            if (!memcmp(c->buf + c->pos, \"HTTP/1.0\", 8)) conn_close = 1;\n"
"        }\n"
"        c->pos = hend;\n"
"        /* read body (or discard it for redirects) */\n"
"        int is_redirect = (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) && location[0];\n"
"        StrBuf *sink = is_redirect ? NULL : body;\n"
"        if (chunked) {\n"
"            for (;;) {\n"
"                /* chunk-size line */\n"
"                size_t le = 0;\n"
"                for (;;) {\n"
"                    for (size_t i = c->pos; i + 1 < c->len; i++) if (c->buf[i] == '\\r' && c->buf[i + 1] == '\\n') { le = i; break; }\n"
"                    if (le) break;\n"
"                    if (ro_http_fill(c) != 0) { ro_http_conn_close(c); return 0; }\n"
"                }\n"
"                char numbuf[32]; size_t nl = le - c->pos; if (nl >= sizeof numbuf) nl = sizeof numbuf - 1;\n"
"                memcpy(numbuf, c->buf + c->pos, nl); numbuf[nl] = 0;\n"
"                long csz = strtol(numbuf, NULL, 16);\n"
"                c->pos = le + 2;\n"
"                if (csz == 0) {\n"
"                    /* trailer until empty line (usually just CRLF) */\n"
"                    for (;;) {\n"
"                        size_t te = 0;\n"
"                        for (size_t i = c->pos; i + 1 < c->len; i++) if (c->buf[i] == '\\r' && c->buf[i + 1] == '\\n') { te = i; break; }\n"
"                        if (te) { if (te == c->pos) { c->pos = te + 2; } else { c->pos = te + 2; continue; } break; }\n"
"                        if (ro_http_fill(c) != 0) { ro_http_conn_close(c); return 0; }\n"
"                    }\n"
"                    break;\n"
"                }\n"
"                long left = csz;\n"
"                while (left > 0) {\n"
"                    if (c->pos >= c->len && ro_http_fill(c) != 0) { ro_http_conn_close(c); return 0; }\n"
"                    size_t avail = c->len - c->pos;\n"
"                    size_t take = (size_t)left < avail ? (size_t)left : avail;\n"
"                    if (sink) sb_putn(sink, c->buf + c->pos, take);\n"
"                    c->pos += take; left -= (long)take;\n"
"                }\n"
"                /* trailing CRLF after chunk data */\n"
"                while (c->len - c->pos < 2 && ro_http_fill(c) == 0) { }\n"
"                if (c->len - c->pos < 2 || memcmp(c->buf + c->pos, \"\\r\\n\", 2)) { ro_http_conn_close(c); return 0; }\n"
"                c->pos += 2;\n"
"            }\n"
"        } else if (clen >= 0) {\n"
"            if (sink && clen > (long)body->cap) { body->buf = xrealloc(body->buf, (size_t)clen + 1); body->cap = (size_t)clen + 1; }\n"
"            long left = clen;\n"
"            while (left > 0) {\n"
"                if (c->pos >= c->len && ro_http_fill(c) != 0) { ro_http_conn_close(c); return 0; }\n"
"                size_t avail = c->len - c->pos;\n"
"                size_t take = (size_t)left < avail ? (size_t)left : avail;\n"
"                if (sink) sb_putn(sink, c->buf + c->pos, take);\n"
"                c->pos += take; left -= (long)take;\n"
"            }\n"
"        } else {\n"
"            /* no length: read to EOF (connection not reusable) */\n"
"            conn_close = 1;\n"
"            if (sink) sb_putn(sink, c->buf + c->pos, c->len - c->pos);\n"
"            c->pos = c->len;\n"
"            while (ro_http_fill(c) == 0) { if (sink) sb_putn(sink, c->buf + c->pos, c->len - c->pos); c->pos = c->len; }\n"
"            ro_http_conn_close(c);\n"
"            *code_out = code;\n"
"            return 1;\n"
"        }\n"
"        if (conn_close) ro_http_conn_close(c);\n"
"        if (is_redirect) {\n"
"            if (redirects >= 10) return 0;\n"
"            if (location[0] == '/') {\n"
"                /* same-host path redirect: rebuild URL */\n"
"                char nb[2048];\n"
"                int nn = snprintf(nb, sizeof nb, \"http://%s%s\", hostport, location);\n"
"                if (nn <= 0 || (size_t)nn >= sizeof nb) return 0;\n"
"                strcpy(urlbuf, nb); url = urlbuf;\n"
"                continue;\n"
"            }\n"
"            if (!strncmp(location, \"http://\", 7)) { strcpy(urlbuf, location); url = urlbuf; continue; }\n"
"            return 0;\n"
"        }\n"
"        *code_out = code;\n"
"        return 1;\n"
"    }\n"
"    return 0;\n"
"}\n"
"static long ro_http_fetch(const char *url, const char *post_data, StrBuf *body) {\n"
"    if (!post_data) { long raw_code = 0; if (ro_http_raw_get(url, body, &raw_code)) return raw_code; body->len = 0; if (body->buf) body->buf[0] = 0; }\n"
"    ro_http_load();\n"
"    if (!ro_http.handle) ro_http_die(\"state\", \"could not load libcurl\");\n"
"    /* Reuse one easy handle per thread: curl_easy_init/cleanup per\n"
"     * request also throws away the keep-alive connection. Reset\n"
"     * restores defaults; options are re-applied below. */\n"
"    static _Thread_local void *ro_http_thread_handle;\n"
"    void *h;\n"
"    if (ro_http_thread_handle && ro_http.easy_reset) { h = ro_http_thread_handle; ro_http.easy_reset(h); }\n"
"    else { h = ro_http.easy_init(); if (!h) ro_http_die(\"state\", \"curl_easy_init failed\"); ro_http_thread_handle = h; }\n"
"    char errbuf[256];\n"
"    errbuf[0] = 0;\n"
"    ro_http.easy_setopt(h, RO_CURLOPT_URL, url);\n"
"    ro_http.easy_setopt(h, RO_CURLOPT_WRITEFUNCTION, ro_http_write_cb);\n"
"    ro_http.easy_setopt(h, RO_CURLOPT_WRITEDATA, body);\n"
"    ro_http.easy_setopt(h, RO_CURLOPT_ERRORBUFFER, errbuf);\n"
"    ro_http.easy_setopt(h, RO_CURLOPT_FOLLOWLOCATION, 1L);\n"
"    ro_http.easy_setopt(h, RO_CURLOPT_TIMEOUT, 30L);\n"
"    if (post_data) {\n"
"        ro_http.easy_setopt(h, RO_CURLOPT_POST, 1L);\n"
"        ro_http.easy_setopt(h, RO_CURLOPT_POSTFIELDS, post_data);\n"
"    }\n"
"    int rc = ro_http.easy_perform(h);\n"
"    long code = 0;\n"
"    if (rc == 0) ro_http.easy_getinfo(h, RO_CURLINFO_RESPONSE_CODE, &code);\n"
"    /* handle retained for reuse (keep-alive); freed at process exit */\n"
"    if (rc != 0) {\n"
"        char msg[640];\n"
"        snprintf(msg, sizeof msg, \"http request to '%s' failed: %s\", url, errbuf[0] ? errbuf : \"connection error\");\n"
"        ro_http_die(\"network\", msg);\n"
"    }\n"
"    return code;\n"
"}\n"
"static char *ro_http_get(const char *url) {\n"
"    StrBuf body = {0};\n"
"    ro_http_fetch(url, NULL, &body);\n"
"    if (!body.buf) sb_puts(&body, \"\");\n"
"    return ro_str_box_take(body.buf);\n"
"}\n"
"static char *ro_http_post(const char *url, const char *data) {\n"
"    StrBuf body = {0};\n"
"    ro_http_fetch(url, data, &body);\n"
"    if (!body.buf) sb_puts(&body, \"\");\n"
"    return ro_str_box_take(body.buf);\n"
"}\n"
"static int64_t ro_http_status(const char *url) {\n"
"    StrBuf body = {0};\n"
"    long code = ro_http_fetch(url, NULL, &body);\n"
"    if (body.buf) free(body.buf);\n"
"    return (int64_t)code;\n"
"}\n"
"\n";

/* Request import (SPEC 10.33): compiled twin of the interpreter's
 * request engine in rolang.c — same libcurl calls, same URL encoding,
 * same header capture, same error messages and exit codes. Emitted
 * after the JSON prelude (ro_resp_json uses ro_json_parse) and after
 * the HTTP prelude (ro_http loader + curl constants). */
static const char EM_REQUEST_PRELUDE[] =
"/* Request import (Python requests in English, libcurl). */\n"
"typedef struct RoResponse { int64_t refcount; int64_t status_code; char *text; char *url; char *headers; } RoResponse;\n"
"typedef struct { char *name; char *value; } RoReqKV;\n"
"typedef struct RoReqSession { RoReqKV *hdrs; int64_t nhdr, cap; int64_t timeout; } RoReqSession;\n"
"static RoReqSession **ro_req_sessions;\n"
"static int64_t ro_req_session_count, ro_req_session_cap;\n"
"static void ro_req_kv_add(RoReqKV **arr, int64_t *n, int64_t *cap, const char *name, const char *value) {\n"
"    if (*n >= *cap) { *cap = *cap ? *cap * 2 : 4; *arr = xrealloc(*arr, sizeof(RoReqKV) * (size_t)*cap); }\n"
"    (*arr)[*n].name = xstrdup2(name);\n"
"    (*arr)[*n].value = xstrdup2(value ? value : \"\");\n"
"    (*n)++;\n"
"}\n"
"static RoReqSession *ro_req_session(int64_t h, const char *fname) {\n"
"    if (h < 1 || h > ro_req_session_count || !ro_req_sessions[h - 1]) {\n"
"        char msg[256];\n"
"        snprintf(msg, sizeof msg, \"%s expects a session made by make_session()\", fname);\n"
"        ro_fatal(\"state\", msg);\n"
"    }\n"
"    return ro_req_sessions[h - 1];\n"
"}\n"
"static int64_t ro_req_make_session(void) {\n"
"    if (ro_req_session_count >= ro_req_session_cap) {\n"
"        ro_req_session_cap = ro_req_session_cap ? ro_req_session_cap * 2 : 8;\n"
"        ro_req_sessions = xrealloc(ro_req_sessions, sizeof(RoReqSession *) * (size_t)ro_req_session_cap);\n"
"    }\n"
"    RoReqSession *s = xmalloc(sizeof(RoReqSession));\n"
"    memset(s, 0, sizeof *s);\n"
"    ro_req_sessions[ro_req_session_count++] = s;\n"
"    return ro_req_session_count;\n"
"}\n"
"static void ro_req_session_header(int64_t h, const char *name, const char *value) {\n"
"    RoReqSession *s = ro_req_session(h, \"session_header\");\n"
"    ro_req_kv_add(&s->hdrs, &s->nhdr, &s->cap, name, value);\n"
"}\n"
"static void ro_req_session_timeout(int64_t h, int64_t secs) {\n"
"    RoReqSession *s = ro_req_session(h, \"session_timeout\");\n"
"    if (secs < 0) ro_fatal(\"range\", \"session timeout must not be negative\");\n"
"    s->timeout = secs;\n"
"}\n"
"static char *ro_req_urlencode(const char *s) {\n"
"    StrBuf sb = {0};\n"
"    for (const unsigned char *p = (const unsigned char *)(s ? s : \"\"); *p; p++) {\n"
"        unsigned char c = *p;\n"
"        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')\n"
"            sb_putc(&sb, (char)c);\n"
"        else if (c == ' ') sb_putc(&sb, '+');\n"
"        else { char b[4]; snprintf(b, sizeof b, \"%%%02X\", c); sb_puts(&sb, b); }\n"
"    }\n"
"    return sb.buf ? sb.buf : xstrdup2(\"\");\n"
"}\n"
"static char *ro_req_full_url(const char *url, int64_t npar, const char *const *pnames, const char *const *pvals) {\n"
"    if (!npar) return xstrdup2(url);\n"
"    StrBuf sb = {0};\n"
"    sb_puts(&sb, url);\n"
"    sb_putc(&sb, strchr(url, '?') ? '&' : '?');\n"
"    for (int64_t i = 0; i < npar; i++) {\n"
"        if (i) sb_putc(&sb, '&');\n"
"        char *k = ro_req_urlencode(pnames[i]);\n"
"        char *v = ro_req_urlencode(pvals[i]);\n"
"        sb_puts(&sb, k);\n"
"        sb_putc(&sb, '=');\n"
"        sb_puts(&sb, v);\n"
"        free(k);\n"
"        free(v);\n"
"    }\n"
"    return sb.buf ? sb.buf : xstrdup2(url);\n"
"}\n"
"static char *ro_req_final_headers(const char *raw) {\n"
"    if (!raw || !*raw) return xstrdup2(\"\");\n"
"    const char *block = raw;\n"
"    size_t rawlen = strlen(raw);\n"
"    for (size_t i = 0; i + 3 < rawlen; i++) {\n"
"        const char *after = NULL;\n"
"        if (raw[i] == '\\r' && raw[i + 1] == '\\n' && raw[i + 2] == '\\r' && raw[i + 3] == '\\n')\n"
"            after = raw + i + 4;\n"
"        else if (raw[i] == '\\n' && i + 1 < rawlen && raw[i + 1] == '\\n' && (i == 0 || raw[i - 1] != '\\r'))\n"
"            after = raw + i + 2;\n"
"        if (after && strncmp(after, \"HTTP/\", 5) == 0) block = after;\n"
"    }\n"
"    const char *p = strchr(block, '\\n');\n"
"    if (!p) return xstrdup2(\"\");\n"
"    p++;\n"
"    StrBuf sb = {0};\n"
"    while (*p) {\n"
"        const char *le = strchr(p, '\\n');\n"
"        size_t ll = le ? (size_t)(le - p) : strlen(p);\n"
"        while (ll > 0 && (p[ll - 1] == '\\r' || p[ll - 1] == ' ' || p[ll - 1] == '\\t')) ll--;\n"
"        if (ll > 0) { sb_putn(&sb, p, ll); sb_putc(&sb, '\\n'); }\n"
"        if (!le) break;\n"
"        p = le + 1;\n"
"    }\n"
"    return sb.buf ? sb.buf : xstrdup2(\"\");\n"
"}\n"
"static char *ro_resp_header_find(const char *headers, const char *name) {\n"
"    if (!headers) return NULL;\n"
"    size_t want = strlen(name);\n"
"    const char *p = headers;\n"
"    while (*p) {\n"
"        const char *le = strchr(p, '\\n');\n"
"        size_t ll = le ? (size_t)(le - p) : strlen(p);\n"
"        const char *colon = memchr(p, ':', ll);\n"
"        if (colon && (size_t)(colon - p) == want && strncasecmp(p, name, want) == 0) {\n"
"            const char *v = colon + 1;\n"
"            while (v < p + ll && (*v == ' ' || *v == '\\t')) v++;\n"
"            size_t vl = (size_t)(p + ll - v);\n"
"            while (vl > 0 && (v[vl - 1] == ' ' || v[vl - 1] == '\\t' || v[vl - 1] == '\\r')) vl--;\n"
"            return strndup(v, vl);\n"
"        }\n"
"        if (!le) break;\n"
"        p = le + 1;\n"
"    }\n"
"    return NULL;\n"
"}\n"
"static RoResponse *ro_req_perform(const char *method_in, const char *url, const char *body, int64_t json_body, int64_t timeout, int64_t session, int64_t nhdr, const char *const *hnames, const char *const *hvals, int64_t npar, const char *const *pnames, const char *const *pvals) {\n"
"    if (timeout < 0) ro_fatal(\"range\", \"request timeout must not be negative\");\n"
"    char method[32];\n"
"    {\n"
"        size_t ml = strlen(method_in);\n"
"        int bad = ml == 0 || ml > 16;\n"
"        for (size_t i = 0; i < ml && !bad; i++) {\n"
"            char c = method_in[i];\n"
"            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))) bad = 1;\n"
"            method[i] = (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;\n"
"        }\n"
"        method[ml < sizeof method ? ml : sizeof method - 1] = 0;\n"
"        if (bad) ro_fatal(\"state\", \"invalid request method (write a method like \\\"GET\\\" or \\\"POST\\\")\");\n"
"    }\n"
"    RoReqSession *sess = session ? ro_req_session(session, \"session request\") : NULL;\n"
"    ro_http_load();\n"
"    if (!ro_http.handle || !ro_http.slist_append) ro_http_die(\"state\", \"could not load libcurl\");\n"
"    char *full = ro_req_full_url(url, npar, pnames, pvals);\n"
"    void *h = ro_http.easy_init();\n"
"    if (!h) ro_http_die(\"state\", \"curl_easy_init failed\");\n"
"    StrBuf body_sb = {0}, hdr_sb = {0};\n"
"    char errbuf[256];\n"
"    errbuf[0] = 0;\n"
"    ro_http.easy_setopt(h, RO_CURLOPT_URL, full);\n"
"    ro_http.easy_setopt(h, RO_CURLOPT_WRITEFUNCTION, ro_http_write_cb);\n"
"    ro_http.easy_setopt(h, RO_CURLOPT_WRITEDATA, &body_sb);\n"
"    ro_http.easy_setopt(h, RO_CURLOPT_HEADERFUNCTION, ro_http_write_cb);\n"
"    ro_http.easy_setopt(h, RO_CURLOPT_HEADERDATA, &hdr_sb);\n"
"    ro_http.easy_setopt(h, RO_CURLOPT_ERRORBUFFER, errbuf);\n"
"    ro_http.easy_setopt(h, RO_CURLOPT_FOLLOWLOCATION, 1L);\n"
"    int64_t to = timeout > 0 ? timeout : (sess && sess->timeout > 0 ? sess->timeout : 30);\n"
"    ro_http.easy_setopt(h, RO_CURLOPT_TIMEOUT, (long)to);\n"
"    ro_http.easy_setopt(h, RO_CURLOPT_CUSTOMREQUEST, method);\n"
"    if (strcmp(method, \"HEAD\") == 0) ro_http.easy_setopt(h, RO_CURLOPT_NOBODY, 1L);\n"
"    if (body) {\n"
"        ro_http.easy_setopt(h, RO_CURLOPT_POSTFIELDS, body);\n"
"        ro_http.easy_setopt(h, RO_CURLOPT_POSTFIELDSIZE, (long)strlen(body));\n"
"    }\n"
"    void *list = NULL;\n"
"    int have_ua = 0, have_ct = 0;\n"
"    for (int pass = 0; pass < 2; pass++) {\n"
"        int64_t nsrc = pass == 0 ? (sess ? sess->nhdr : 0) : nhdr;\n"
"        for (int64_t i = 0; i < nsrc; i++) {\n"
"            const char *nm = pass == 0 ? sess->hdrs[i].name : hnames[i];\n"
"            const char *vl = pass == 0 ? sess->hdrs[i].value : hvals[i];\n"
"            if (strcasecmp(nm, \"User-Agent\") == 0) have_ua = 1;\n"
"            if (strcasecmp(nm, \"Content-Type\") == 0) have_ct = 1;\n"
"            char line[1024];\n"
"            snprintf(line, sizeof line, \"%s: %s\", nm, vl);\n"
"            list = ro_http.slist_append(list, line);\n"
"        }\n"
"    }\n"
"    if (json_body && body && !have_ct)\n"
"        list = ro_http.slist_append(list, \"Content-Type: application/json\");\n"
"    if (!have_ua) {\n"
"        char ua[96];\n"
"        snprintf(ua, sizeof ua, \"User-Agent: %s\", RO_REQ_UA);\n"
"        list = ro_http.slist_append(list, ua);\n"
"    }\n"
"    if (list) ro_http.easy_setopt(h, RO_CURLOPT_HTTPHEADER, list);\n"
"    int rc = ro_http.easy_perform(h);\n"
"    long code = 0;\n"
"    char *eff = NULL;\n"
"    if (rc == 0) {\n"
"        ro_http.easy_getinfo(h, RO_CURLINFO_RESPONSE_CODE, &code);\n"
"        char *e = NULL;\n"
"        ro_http.easy_getinfo(h, RO_CURLINFO_EFFECTIVE_URL, &e);\n"
"        if (e) eff = xstrdup2(e);\n"
"    }\n"
"    ro_http.easy_cleanup(h);\n"
"    if (list && ro_http.slist_free_all) ro_http.slist_free_all(list);\n"
"    if (rc != 0) {\n"
"        char msg[640];\n"
"        snprintf(msg, sizeof msg, \"request to '%s' failed: %s\", url, errbuf[0] ? errbuf : \"connection error\");\n"
"        free(full);\n"
"        free(eff);\n"
"        free(body_sb.buf);\n"
"        ro_http_die(\"network\", msg);\n"
"    }\n"
"    RoResponse *r = xmalloc(sizeof(RoResponse));\n"
"    memset(r, 0, sizeof *r);\n"
"    r->refcount = 1;\n"
"    r->status_code = (int64_t)code;\n"
"    r->text = body_sb.buf ? body_sb.buf : xstrdup2(\"\");\n"
"    r->url = eff ? eff : xstrdup2(url);\n"
"    r->headers = ro_req_final_headers(hdr_sb.buf ? hdr_sb.buf : \"\");\n"
"    free(hdr_sb.buf);\n"
"    free(full);\n"
"    return r;\n"
"}\n"
"static int64_t ro_resp_status(RoResponse *r) { return r ? r->status_code : 0; }\n"
"static _Bool ro_resp_ok(RoResponse *r) { return r && r->status_code < 400; }\n"
"static int64_t ro_resp_clen(RoResponse *r) { return r && r->text ? (int64_t)strlen(r->text) : 0; }\n"
"static char *ro_resp_text(RoResponse *r) { return ro_str_box_take(xstrdup2(r && r->text ? r->text : \"\")); }\n"
"static char *ro_resp_url(RoResponse *r) { return ro_str_box_take(xstrdup2(r && r->url ? r->url : \"\")); }\n"
"static RoJson *ro_resp_json(RoResponse *r) { return ro_json_parse(r && r->text ? r->text : \"\"); }\n"
"static char *ro_resp_header(RoResponse *r, const char *name) {\n"
"    char *v = ro_resp_header_find(r ? r->headers : NULL, name);\n"
"    if (!v) {\n"
"        char msg[640];\n"
"        snprintf(msg, sizeof msg, \"response has no header '%s'\", name);\n"
"        ro_fatal(\"range\", msg);\n"
"    }\n"
"    return ro_str_box_take(v);\n"
"}\n"
"static char *ro_resp_header_or(RoResponse *r, const char *name, const char *fallback) {\n"
"    char *v = ro_resp_header_find(r ? r->headers : NULL, name);\n"
"    if (!v) v = xstrdup2(fallback ? fallback : \"\");\n"
"    return ro_str_box_take(v);\n"
"}\n"
"static _Bool ro_resp_has_header(RoResponse *r, const char *name) {\n"
"    char *v = ro_resp_header_find(r ? r->headers : NULL, name);\n"
"    int has = v != NULL;\n"
"    free(v);\n"
"    return has;\n"
"}\n"
"static void ro_resp_release(void *p) {\n"
"    RoResponse *r = (RoResponse *)p;\n"
"    if (!r) return;\n"
"    if (--r->refcount > 0) return;\n"
"    free(r->text);\n"
"    free(r->url);\n"
"    free(r->headers);\n"
"    free(r);\n"
"}\n"
"static void ro_fmt_resp(StrBuf *sb, const void *p) {\n"
"    const RoResponse *r = (const RoResponse *)p;\n"
"    char buf[64];\n"
"    snprintf(buf, sizeof buf, \"<response %lld>\", (long long)(r ? r->status_code : 0));\n"
"    sb_puts(sb, buf);\n"
"}\n"
"static RoVal ro_box_response(RoResponse *r) {\n"
"    RoVal v;\n"
"    v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"response\";\n"
"    v.ptr = r; v.fmt = ro_fmt_resp;\n"
"    return v;\n"
"}\n"
"\n";

static const char EM_BACKEND_PRELUDE[] =
"/* Backend import (REST APIs + microservices), optimized compiled\n"
" * twin of the interpreter runtime in rolang.c: identical on the\n"
" * wire, but the hot path is allocation-free. Header/param/query/\n"
" * response-header entries live in fixed inline tables, request\n"
" * lines and headers are parsed into stack buffers, body and reply\n"
" * buffers are reused per connection, and each response is a single\n"
" * writev. Handlers arrive as void* closure boxes\n"
" * (Closure_fn____void layout: refcount, env, release_env, call)\n"
" * built by the emitter for \"() -> void\". */\n"
"#include <arpa/inet.h>\n"
"#include <netdb.h>\n"
"#include <netinet/in.h>\n"
"#include <netinet/tcp.h>\n"
"#include <sys/socket.h>\n"
"#include <sys/time.h>\n"
"#include <sys/uio.h>\n"
"#include <poll.h>\n"
"#include <strings.h>\n"
"#ifndef MSG_NOSIGNAL\n"
"#define MSG_NOSIGNAL 0\n"
"#endif\n"
"static _Noreturn void ro_backend_die(const char *kind, const char *msg) {\n"
"    int code = strcmp(kind, \"network\") == 0 ? 8 : 10;\n"
"    fprintf(stderr, \"error[%s]: %s\\n\", kind, msg);\n"
"    exit(code);\n"
"}\n"
"/* Fixed-size key/value tables: no heap traffic per request. Keys\n"
" * longer than 95 chars and values longer than 1023 chars truncate;\n"
" * 16 entries per table is ample for params/query/headers. */\n"
"#define RO_BE_KV_MAX 16\n"
"typedef struct { char key[96]; char val[1024]; } RoBackendKV;\n"
"typedef struct { RoBackendKV v[RO_BE_KV_MAX]; int n; } RoBackendKVs;\n"
"static void ro_be_copy_str(char *dst, size_t cap, const char *src) {\n"
"    size_t n = src ? strlen(src) : 0;\n"
"    if (n >= cap) n = cap - 1;\n"
"    if (n) memcpy(dst, src, n);\n"
"    dst[n] = '\\0';\n"
"}\n"
"static void ro_be_copy_range(char *dst, size_t cap, const char *src, size_t n) {\n"
"    if (n >= cap) n = cap - 1;\n"
"    if (n) memcpy(dst, src, n);\n"
"    dst[n] = '\\0';\n"
"}\n"
"static void ro_be_put_i64(StrBuf *sb, int64_t v) {\n"
"    char tmp[24]; int n = 0; int neg = v < 0;\n"
"    uint64_t u = neg ? (uint64_t)(-(v + 1)) + 1 : (uint64_t)v;\n"
"    if (!u) { sb_putc(sb, '0'); return; }\n"
"    while (u) { tmp[n++] = (char)('0' + (u % 10)); u /= 10; }\n"
"    if (neg) sb_putc(sb, '-');\n"
"    while (n) sb_putc(sb, tmp[--n]);\n"
"}\n"
"static void ro_be_kv_set(RoBackendKVs *k, const char *key, const char *val) {\n"
"    for (int i = 0; i < k->n; i++) {\n"
"        if (strcmp(k->v[i].key, key) == 0) {\n"
"            ro_be_copy_str(k->v[i].val, sizeof k->v[i].val, val);\n"
"            return;\n"
"        }\n"
"    }\n"
"    if (k->n >= RO_BE_KV_MAX) return;\n"
"    ro_be_copy_str(k->v[k->n].key, sizeof k->v[k->n].key, key);\n"
"    ro_be_copy_str(k->v[k->n].val, sizeof k->v[k->n].val, val);\n"
"    k->n++;\n"
"}\n"
"static const char *ro_be_kv_get_ci(const RoBackendKVs *k, const char *key) {\n"
"    for (int i = 0; i < k->n; i++)\n"
"        if (!strcasecmp(k->v[i].key, key)) return k->v[i].val;\n"
"    return NULL;\n"
"}\n"
"typedef struct RoBackendClosure {\n"
"    int64_t refcount;\n"
"    void *env;\n"
"    void (*release_env)(void *);\n"
"    void (*call)(void *);\n"
"} RoBackendClosure;\n"
"typedef struct {\n"
"    char *method;\n"
"    char *pattern;\n"
"    void *ctx;\n"
"    int builtin_health;\n"
"} RoBackendRoute;\n"
"typedef struct { char *prefix; char *folder; } RoBackendStatic;\n"
"typedef struct { char *ip; int64_t window_start; int64_t count; } RoBackendRate;\n"
"typedef struct RoBackend {\n"
"    RoBackendRoute *routes; int route_count, route_cap;\n"
"    RoBackendStatic *statics; int stat_count, stat_cap;\n"
"    void *not_found_ctx; int has_not_found;\n"
"    char *api_key;\n"
"    int cors, log_on;\n"
"    int64_t rate_per_min;\n"
"    int64_t body_limit;\n"
"    RoBackendRate *rates; int rate_count, rate_cap;\n"
"    pthread_mutex_t lock;\n"
"    volatile int64_t served;\n"
"} RoBackend;\n"
"typedef struct RoBackendReq {\n"
"    int active;\n"
"    char method[32];\n"
"    char path[4096];\n"
"    RoBackendKVs params;\n"
"    RoBackendKVs query;\n"
"    RoBackendKVs headers;\n"
"    const char *body; size_t body_len;\n"
"    char ip[64];\n"
"    int status;\n"
"    int replied;\n"
"    int force_close;\n"
"    char content_type[128];\n"
"    StrBuf body_out;\n"
"    RoBackendKVs resp_headers;\n"
"} RoBackendReq;\n"
"static _Thread_local RoBackendReq *ro_be_cur;\n"
"static void ro_be_url_decode(char *s, int plus_is_space) {\n"
"    char *r = s, *w = s;\n"
"    while (*r) {\n"
"        if (*r == '%' && isxdigit((unsigned char)r[1]) && isxdigit((unsigned char)r[2])) {\n"
"            int hi = isdigit((unsigned char)r[1]) ? r[1] - '0' : (tolower((unsigned char)r[1]) - 'a' + 10);\n"
"            int lo = isdigit((unsigned char)r[2]) ? r[2] - '0' : (tolower((unsigned char)r[2]) - 'a' + 10);\n"
"            *w++ = (char)(hi * 16 + lo);\n"
"            r += 3;\n"
"        } else if (*r == '+' && plus_is_space) {\n"
"            *w++ = ' ';\n"
"            r++;\n"
"        } else {\n"
"            *w++ = *r++;\n"
"        }\n"
"    }\n"
"    *w = '\\0';\n"
"}\n"
"static const char *ro_be_reason(int status) {\n"
"    switch (status) {\n"
"        case 200: return \"OK\";\n"
"        case 201: return \"Created\";\n"
"        case 202: return \"Accepted\";\n"
"        case 204: return \"No Content\";\n"
"        case 301: return \"Moved Permanently\";\n"
"        case 302: return \"Found\";\n"
"        case 304: return \"Not Modified\";\n"
"        case 400: return \"Bad Request\";\n"
"        case 401: return \"Unauthorized\";\n"
"        case 403: return \"Forbidden\";\n"
"        case 404: return \"Not Found\";\n"
"        case 405: return \"Method Not Allowed\";\n"
"        case 409: return \"Conflict\";\n"
"        case 413: return \"Payload Too Large\";\n"
"        case 414: return \"URI Too Long\";\n"
"        case 415: return \"Unsupported Media Type\";\n"
"        case 422: return \"Unprocessable Entity\";\n"
"        case 429: return \"Too Many Requests\";\n"
"        case 500: return \"Internal Server Error\";\n"
"        case 501: return \"Not Implemented\";\n"
"        case 502: return \"Bad Gateway\";\n"
"        case 503: return \"Service Unavailable\";\n"
"        default: return \"Status\";\n"
"    }\n"
"}\n"
"static void ro_be_reply_set(RoBackendReq *req, int status, const char *content_type,\n"
"                            const char *body, size_t body_len) {\n"
"    req->status = status;\n"
"    req->replied = 1;\n"
"    ro_be_copy_str(req->content_type, sizeof req->content_type, content_type ? content_type : \"text/plain\");\n"
"    req->body_out.len = 0;\n"
"    if (req->body_out.buf) req->body_out.buf[0] = '\\0';\n"
"    if (body && body_len) sb_putn(&req->body_out, body, body_len);\n"
"}\n"
"static void ro_be_json_escape_into(StrBuf *sb, const char *s) {\n"
"    sb_putc(sb, '\"');\n"
"    for (const unsigned char *p = (const unsigned char *)(s ? s : \"\"); *p; p++) {\n"
"        switch (*p) {\n"
"            case '\"': sb_puts(sb, \"\\\\\\\"\"); break;\n"
"            case '\\\\': sb_puts(sb, \"\\\\\\\\\"); break;\n"
"            case '\\n': sb_puts(sb, \"\\\\n\"); break;\n"
"            case '\\r': sb_puts(sb, \"\\\\r\"); break;\n"
"            case '\\t': sb_puts(sb, \"\\\\t\"); break;\n"
"            default:\n"
"                if (*p < 0x20) {\n"
"                    char tmp[8];\n"
"                    snprintf(tmp, sizeof tmp, \"\\\\u%04x\", *p);\n"
"                    sb_puts(sb, tmp);\n"
"                } else sb_putc(sb, (char)*p);\n"
"        }\n"
"    }\n"
"    sb_putc(sb, '\"');\n"
"}\n"
"static void ro_be_reply_error(RoBackendReq *req, int status, const char *msg) {\n"
"    StrBuf sb = {0};\n"
"    sb_puts(&sb, \"{\\\"error\\\":\");\n"
"    ro_be_json_escape_into(&sb, msg ? msg : \"\");\n"
"    sb_putc(&sb, '}');\n"
"    ro_be_reply_set(req, status, \"application/json\", sb.buf ? sb.buf : \"{}\", sb.len);\n"
"    free(sb.buf);\n"
"}\n"
"static int ro_be_pattern_match(const char *pat, const char *path, RoBackendKVs *params) {\n"
"    const char *p = pat, *s = path;\n"
"    for (;;) {\n"
"        if (*p == '\\0') return *s == '\\0';\n"
"        if (p[0] == '*' && (p[1] == '\\0' || p[1] == '/')) {\n"
"            ro_be_kv_set(params, \"*\", s);\n"
"            return 1;\n"
"        }\n"
"        if (*p == '/') {\n"
"            if (*s != '/') return 0;\n"
"            p++; s++;\n"
"            continue;\n"
"        }\n"
"        if (*p == ':') {\n"
"            const char *ps = p + 1, *pe = ps;\n"
"            while (*pe && *pe != '/') pe++;\n"
"            const char *ss = s;\n"
"            while (*ss && *ss != '/') ss++;\n"
"            if (ss == s) return 0;\n"
"            char name[96], val[1024];\n"
"            size_t nl = (size_t)(pe - ps), vl = (size_t)(ss - s);\n"
"            if (nl >= sizeof name) nl = sizeof name - 1;\n"
"            if (vl >= sizeof val) vl = sizeof val - 1;\n"
"            memcpy(name, ps, nl); name[nl] = 0;\n"
"            memcpy(val, s, vl); val[vl] = 0;\n"
"            ro_be_kv_set(params, name, val);\n"
"            p = pe; s = ss;\n"
"            continue;\n"
"        }\n"
"        if (*p != *s) return 0;\n"
"        p++; s++;\n"
"    }\n"
"}\n"
"static void ro_backend_invoke(void *ctx) {\n"
"    if (!ctx) return;\n"
"    RoBackendClosure *cl = (RoBackendClosure *)ctx;\n"
"    cl->call(cl->env);\n"
"}\n"
"static const char *ro_be_content_type_for(const char *path) {\n"
"    size_t n = strlen(path);\n"
"    struct { const char *ext; const char *ct; } types[] = {\n"
"        {\".html\", \"text/html\"}, {\".htm\", \"text/html\"}, {\".css\", \"text/css\"},\n"
"        {\".js\", \"application/javascript\"}, {\".json\", \"application/json\"},\n"
"        {\".txt\", \"text/plain\"}, {\".png\", \"image/png\"}, {\".jpg\", \"image/jpeg\"},\n"
"        {\".jpeg\", \"image/jpeg\"}, {\".gif\", \"image/gif\"}, {\".svg\", \"image/svg+xml\"},\n"
"        {\".ico\", \"image/x-icon\"}, {\".pdf\", \"application/pdf\"}, {\".xml\", \"text/xml\"},\n"
"        {NULL, NULL}\n"
"    };\n"
"    for (int i = 0; types[i].ext; i++) {\n"
"        size_t el = strlen(types[i].ext);\n"
"        if (n >= el && !strcasecmp(path + n - el, types[i].ext)) return types[i].ct;\n"
"    }\n"
"    return \"application/octet-stream\";\n"
"}\n"
"static void ro_backend_dispatch(RoBackend *be, RoBackendReq *req) {\n"
"    if (be->rate_per_min > 0) {\n"
"        int64_t now = (int64_t)time(NULL);\n"
"        int limited = 0;\n"
"        pthread_mutex_lock(&be->lock);\n"
"        RoBackendRate *slot = NULL;\n"
"        for (int i = 0; i < be->rate_count; i++)\n"
"            if (strcmp(be->rates[i].ip, req->ip) == 0) { slot = &be->rates[i]; break; }\n"
"        if (!slot) {\n"
"            if (be->rate_count >= be->rate_cap) {\n"
"                be->rate_cap = be->rate_cap ? be->rate_cap * 2 : 16;\n"
"                be->rates = xrealloc(be->rates, sizeof(RoBackendRate) * (size_t)be->rate_cap);\n"
"            }\n"
"            slot = &be->rates[be->rate_count++];\n"
"            slot->ip = xstrdup2(req->ip);\n"
"            slot->window_start = now;\n"
"            slot->count = 0;\n"
"        }\n"
"        if (now - slot->window_start >= 60) { slot->window_start = now; slot->count = 0; }\n"
"        slot->count++;\n"
"        limited = slot->count > be->rate_per_min;\n"
"        pthread_mutex_unlock(&be->lock);\n"
"        if (limited) { ro_be_reply_error(req, 429, \"too many requests\"); return; }\n"
"    }\n"
"    if (be->api_key) {\n"
"        const char *key = ro_be_kv_get_ci(&req->headers, \"X-API-Key\");\n"
"        if (!key || strcmp(key, be->api_key) != 0) {\n"
"            ro_be_reply_error(req, 401, \"unauthorized\");\n"
"            return;\n"
"        }\n"
"    }\n"
"    if (be->cors && strcmp(req->method, \"OPTIONS\") == 0) {\n"
"        req->status = 204;\n"
"        req->replied = 1;\n"
"        ro_be_kv_set(&req->resp_headers, \"Access-Control-Allow-Methods\",\n"
"                     \"GET, POST, PUT, PATCH, DELETE, OPTIONS\");\n"
"        ro_be_kv_set(&req->resp_headers, \"Access-Control-Allow-Headers\", \"*\");\n"
"        return;\n"
"    }\n"
"    for (int i = 0; i < be->route_count; i++) {\n"
"        RoBackendRoute *rt = &be->routes[i];\n"
"        if (strcmp(rt->method, \"*\") != 0 && strcmp(rt->method, req->method) != 0) continue;\n"
"        int saved_n = req->params.n;\n"
"        if (!ro_be_pattern_match(rt->pattern, req->path, &req->params)) {\n"
"            req->params.n = saved_n;\n"
"            continue;\n"
"        }\n"
"        if (rt->builtin_health) {\n"
"            ro_be_reply_set(req, 200, \"application/json\", \"{\\\"status\\\":\\\"ok\\\"}\",\n"
"                            strlen(\"{\\\"status\\\":\\\"ok\\\"}\"));\n"
"            return;\n"
"        }\n"
"        ro_backend_invoke(rt->ctx);\n"
"        if (!req->replied) {\n"
"            req->status = 200;\n"
"            req->replied = 1;\n"
"        }\n"
"        return;\n"
"    }\n"
"    if (strcmp(req->method, \"GET\") == 0) {\n"
"        for (int i = 0; i < be->stat_count; i++) {\n"
"            const char *prefix = be->statics[i].prefix;\n"
"            size_t plen = strlen(prefix);\n"
"            const char *rest = NULL;\n"
"            if (strcmp(prefix, \"/\") == 0) rest = req->path;\n"
"            else if (strncmp(req->path, prefix, plen) == 0 && req->path[plen] == '/') rest = req->path + plen;\n"
"            if (!rest) continue;\n"
"            int bad = 0;\n"
"            for (const char *s = rest; *s; s++)\n"
"                if ((s == rest || s[-1] == '/') && s[0] == '.' && s[1] == '.' &&\n"
"                    (s[2] == '/' || s[2] == '\\0')) { bad = 1; break; }\n"
"            if (bad) { ro_be_reply_error(req, 404, \"not found\"); return; }\n"
"            StrBuf path = {0};\n"
"            sb_puts(&path, be->statics[i].folder);\n"
"            if (rest[0] != '/') sb_putc(&path, '/');\n"
"            sb_puts(&path, rest);\n"
"            FILE *f = path.buf ? fopen(path.buf, \"rb\") : NULL;\n"
"            if (!f) { free(path.buf); continue; }\n"
"            StrBuf content = {0};\n"
"            char chunk[8192];\n"
"            size_t got;\n"
"            while ((got = fread(chunk, 1, sizeof chunk, f)) > 0) sb_putn(&content, chunk, got);\n"
"            fclose(f);\n"
"            ro_be_reply_set(req, 200, ro_be_content_type_for(path.buf ? path.buf : \"\"),\n"
"                            content.buf ? content.buf : \"\", content.len);\n"
"            free(content.buf);\n"
"            free(path.buf);\n"
"            return;\n"
"        }\n"
"    }\n"
"    if (be->has_not_found) {\n"
"        ro_backend_invoke(be->not_found_ctx);\n"
"        if (!req->replied) ro_be_reply_error(req, 404, \"not found\");\n"
"        return;\n"
"    }\n"
"    ro_be_reply_error(req, 404, \"not found\");\n"
"}\n"
"typedef struct {\n"
"    int fd;\n"
"    char buf[16384]; size_t pos, len;\n"
"    StrBuf body_acc, reply_acc, head_acc;\n"
"} RoBackendConn;\n"
"static int ro_be_conn_fill(RoBackendConn *c) {\n"
"    if (c->pos > 0) {\n"
"        memmove(c->buf, c->buf + c->pos, c->len - c->pos);\n"
"        c->len -= c->pos;\n"
"        c->pos = 0;\n"
"    }\n"
"    if (c->len >= sizeof c->buf) return -1;\n"
"    ssize_t n = recv(c->fd, c->buf + c->len, sizeof c->buf - c->len, 0);\n"
"    if (n == 0) return 0;\n"
"    if (n < 0) return -1;\n"
"    c->len += (size_t)n;\n"
"    return 1;\n"
"}\n"
"static int ro_be_read_line(RoBackendConn *c, char *out, size_t cap) {\n"
"    size_t outlen = 0;\n"
"    for (;;) {\n"
"        char *nl = memchr(c->buf + c->pos, '\\n', c->len - c->pos);\n"
"        if (nl) {\n"
"            size_t seg = (size_t)(nl - (c->buf + c->pos));\n"
"            if (outlen + seg + 1 > cap) return -1;\n"
"            memcpy(out + outlen, c->buf + c->pos, seg);\n"
"            outlen += seg;\n"
"            c->pos = (size_t)(nl - c->buf) + 1;\n"
"            out[outlen] = '\\0';\n"
"            if (outlen > 0 && out[outlen - 1] == '\\r') out[--outlen] = '\\0';\n"
"            return 1;\n"
"        }\n"
"        size_t avail = c->len - c->pos;\n"
"        if (outlen + avail + 1 > cap) return -1;\n"
"        memcpy(out + outlen, c->buf + c->pos, avail);\n"
"        outlen += avail;\n"
"        c->pos = c->len;\n"
"        int r = ro_be_conn_fill(c);\n"
"        if (r == 0) return outlen ? -1 : 0;\n"
"        if (r < 0) return -1;\n"
"    }\n"
"}\n"
"static int ro_be_read_exact(RoBackendConn *c, StrBuf *out, size_t want) {\n"
"    size_t done = 0;\n"
"    while (done < want) {\n"
"        if (c->pos >= c->len) {\n"
"            int r = ro_be_conn_fill(c);\n"
"            if (r <= 0) return -1;\n"
"        }\n"
"        size_t avail = c->len - c->pos;\n"
"        size_t take = avail < want - done ? avail : want - done;\n"
"        sb_putn(out, c->buf + c->pos, take);\n"
"        c->pos += take;\n"
"        done += take;\n"
"    }\n"
"    return 0;\n"
"}\n"
"static int ro_be_writev_all(int fd, StrBuf *head, StrBuf *body) {\n"
"    struct iovec iov[2];\n"
"    int niov = 0;\n"
"    if (head->len) {\n"
"        iov[niov].iov_base = head->buf;\n"
"        iov[niov].iov_len = head->len;\n"
"        niov++;\n"
"    }\n"
"    if (body->len) {\n"
"        iov[niov].iov_base = body->buf;\n"
"        iov[niov].iov_len = body->len;\n"
"        niov++;\n"
"    }\n"
"    int done = 0;\n"
"    while (done < niov) {\n"
"        ssize_t n = writev(fd, iov + done, niov - done);\n"
"        if (n < 0) {\n"
"            if (errno == EINTR) continue;\n"
"            return -1;\n"
"        }\n"
"        if (n == 0) return -1;\n"
"        size_t left = (size_t)n;\n"
"        while (left && done < niov) {\n"
"            if (left < iov[done].iov_len) {\n"
"                iov[done].iov_base = (char *)iov[done].iov_base + left;\n"
"                iov[done].iov_len -= left;\n"
"                left = 0;\n"
"            } else {\n"
"                left -= iov[done].iov_len;\n"
"                iov[done].iov_len = 0;\n"
"                done++;\n"
"            }\n"
"        }\n"
"    }\n"
"    return 0;\n"
"}\n"
"typedef struct { int fd; RoBackend *be; char ip[64]; } RoBackendConnArg;\n"
"static void *ro_backend_conn_main(void *argp) {\n"
"    RoBackendConnArg *arg = (RoBackendConnArg *)argp;\n"
"    RoBackend *be = arg->be;\n"
"    RoBackendConn conn;\n"
"    memset(&conn, 0, sizeof conn);\n"
"    conn.fd = arg->fd;\n"
"    struct timeval tv;\n"
"    tv.tv_sec = 30; tv.tv_usec = 0;\n"
"    setsockopt(arg->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);\n"
"    setsockopt(arg->fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);\n"
"    {\n"
"        int one = 1;\n"
"        setsockopt(arg->fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);\n"
"    }\n"
"    int dead = 0;\n"
"    while (!dead) {\n"
"        RoBackendReq req;\n"
"        req.active = 1;\n"
"        req.params.n = 0;\n"
"        req.query.n = 0;\n"
"        req.headers.n = 0;\n"
"        req.resp_headers.n = 0;\n"
"        req.body = \"\";\n"
"        req.body_len = 0;\n"
"        req.status = 200;\n"
"        req.replied = 0;\n"
"        req.force_close = 0;\n"
"        ro_be_copy_str(req.content_type, sizeof req.content_type, \"text/plain\");\n"
"        ro_be_copy_str(req.ip, sizeof req.ip, arg->ip);\n"
"        req.body_out = conn.reply_acc;\n"
"        req.body_out.len = 0;\n"
"        if (req.body_out.buf) req.body_out.buf[0] = '\\0';\n"
"        char line[8192];\n"
"        int lr = ro_be_read_line(&conn, line, sizeof line);\n"
"        if (lr <= 0) break;\n"
"        char *sp1 = strchr(line, ' ');\n"
"        char *sp2 = sp1 ? strchr(sp1 + 1, ' ') : NULL;\n"
"        if (!sp1 || !sp2) {\n"
"            ro_be_reply_error(&req, 400, \"bad request\");\n"
"            req.force_close = 1;\n"
"            goto respond;\n"
"        }\n"
"        ro_be_copy_range(req.method, sizeof req.method, line, (size_t)(sp1 - line));\n"
"        char target[8192];\n"
"        ro_be_copy_range(target, sizeof target, sp1 + 1, (size_t)(sp2 - (sp1 + 1)));\n"
"        char version[32];\n"
"        ro_be_copy_str(version, sizeof version, sp2 + 1);\n"
"        int64_t content_length = 0;\n"
"        int chunked = 0, expect_continue = 0;\n"
"        for (;;) {\n"
"            char hl[8192];\n"
"            int hr = ro_be_read_line(&conn, hl, sizeof hl);\n"
"            if (hr <= 0) { dead = 1; break; }\n"
"            if (hl[0] == '\\0') break;\n"
"            char *colon = strchr(hl, ':');\n"
"            if (!colon) continue;\n"
"            char hname[96];\n"
"            ro_be_copy_range(hname, sizeof hname, hl, (size_t)(colon - hl));\n"
"            char *hv = colon + 1;\n"
"            while (*hv == ' ' || *hv == '\\t') hv++;\n"
"            char *hend = hv + strlen(hv);\n"
"            while (hend > hv && (hend[-1] == ' ' || hend[-1] == '\\t' || hend[-1] == '\\r')) *--hend = '\\0';\n"
"            ro_be_kv_set(&req.headers, hname, hv);\n"
"            if (!strcasecmp(hname, \"Content-Length\")) content_length = strtoll(hv, NULL, 10);\n"
"            else if (!strcasecmp(hname, \"Transfer-Encoding\") &&\n"
"                     strcasestr(hv, \"chunked\")) chunked = 1;\n"
"            else if (!strcasecmp(hname, \"Expect\") &&\n"
"                     strcasestr(hv, \"100-continue\")) expect_continue = 1;\n"
"        }\n"
"        if (dead) break;\n"
"        if (expect_continue) {\n"
"            const char *cont = \"HTTP/1.1 100 Continue\\r\\n\\r\\n\";\n"
"            ssize_t w = write(arg->fd, cont, strlen(cont));\n"
"            (void)w;\n"
"        }\n"
"        {\n"
"            conn.body_acc.len = 0;\n"
"            if (conn.body_acc.buf) conn.body_acc.buf[0] = '\\0';\n"
"            int body_err = 0;\n"
"            if (chunked) {\n"
"                for (;;) {\n"
"                    char szline[64];\n"
"                    if (ro_be_read_line(&conn, szline, sizeof szline) <= 0) { body_err = 1; break; }\n"
"                    long sz = strtol(szline, NULL, 16);\n"
"                    if (sz < 0) { body_err = 1; break; }\n"
"                    if ((int64_t)(conn.body_acc.len + (size_t)sz) > be->body_limit) { body_err = 2; break; }\n"
"                    if (sz == 0) {\n"
"                        char trail[256];\n"
"                        for (;;) {\n"
"                            int tr = ro_be_read_line(&conn, trail, sizeof trail);\n"
"                            if (tr <= 0 || trail[0] == '\\0') break;\n"
"                        }\n"
"                        break;\n"
"                    }\n"
"                    if (ro_be_read_exact(&conn, &conn.body_acc, (size_t)sz) < 0) { body_err = 1; break; }\n"
"                    {\n"
"                        StrBuf scratch = {0};\n"
"                        if (ro_be_read_exact(&conn, &scratch, 2) < 0) { free(scratch.buf); body_err = 1; break; }\n"
"                        free(scratch.buf);\n"
"                    }\n"
"                }\n"
"            } else if (content_length > 0) {\n"
"                if (content_length > be->body_limit) body_err = 2;\n"
"                else if (ro_be_read_exact(&conn, &conn.body_acc, (size_t)content_length) < 0) body_err = 1;\n"
"            }\n"
"            req.body = conn.body_acc.buf ? conn.body_acc.buf : \"\";\n"
"            req.body_len = conn.body_acc.len;\n"
"            if (body_err == 2) {\n"
"                ro_be_reply_error(&req, 413, \"request body too large\");\n"
"                req.force_close = 1;\n"
"                goto respond;\n"
"            }\n"
"            if (body_err) { dead = 1; break; }\n"
"        }\n"
"        {\n"
"            char *q = strchr(target, '?');\n"
"            if (q) {\n"
"                ro_be_copy_range(req.path, sizeof req.path, target, (size_t)(q - target));\n"
"            } else {\n"
"                ro_be_copy_str(req.path, sizeof req.path, target);\n"
"            }\n"
"            ro_be_url_decode(req.path, 0);\n"
"            if (q) {\n"
"                char *p = q + 1;\n"
"                while (*p) {\n"
"                    char *amp = strchr(p, '&');\n"
"                    if (amp) *amp = '\\0';\n"
"                    char *eq = strchr(p, '=');\n"
"                    char *v;\n"
"                    if (eq) { *eq = '\\0'; v = eq + 1; }\n"
"                    else v = p + strlen(p);\n"
"                    ro_be_url_decode(p, 1);\n"
"                    ro_be_url_decode(v, 1);\n"
"                    ro_be_kv_set(&req.query, p, v);\n"
"                    if (!amp) break;\n"
"                    p = amp + 1;\n"
"                }\n"
"            }\n"
"        }\n"
"        {\n"
"            RoBackendReq *prev = ro_be_cur;\n"
"            ro_be_cur = &req;\n"
"            ro_backend_dispatch(be, &req);\n"
"            ro_be_cur = prev;\n"
"        }\n"
"        {\n"
"            const char *conn_hdr = ro_be_kv_get_ci(&req.headers, \"Connection\");\n"
"            int http11 = strncmp(version, \"HTTP/1.1\", 8) == 0;\n"
"            int ka = http11;\n"
"            if (conn_hdr) {\n"
"                if (strcasestr(conn_hdr, \"close\")) ka = 0;\n"
"                else if (strcasestr(conn_hdr, \"keep-alive\")) ka = 1;\n"
"            }\n"
"            if (req.force_close) ka = 0;\n"
"            conn.head_acc.len = 0;\n"
"            if (conn.head_acc.buf) conn.head_acc.buf[0] = '\\0';\n"
"            sb_puts(&conn.head_acc, \"HTTP/1.1 \");\n"
"            ro_be_put_i64(&conn.head_acc, req.status);\n"
"            sb_putc(&conn.head_acc, ' ');\n"
"            sb_puts(&conn.head_acc, ro_be_reason(req.status));\n"
"            sb_puts(&conn.head_acc, \"\\r\\nContent-Type: \");\n"
"            { const char *ct = ro_be_kv_get_ci(&req.resp_headers, \"Content-Type\"); sb_puts(&conn.head_acc, ct ? ct : req.content_type); }\n"
"            sb_puts(&conn.head_acc, \"\\r\\nContent-Length: \");\n"
"            ro_be_put_i64(&conn.head_acc, (int64_t)req.body_out.len);\n"
"            sb_puts(&conn.head_acc, \"\\r\\n\");\n"
"            for (int i = 0; i < req.resp_headers.n; i++) {\n"
"                if (!strcasecmp(req.resp_headers.v[i].key, \"Content-Type\")) continue;\n"
"                sb_puts(&conn.head_acc, req.resp_headers.v[i].key);\n"
"                sb_puts(&conn.head_acc, \": \");\n"
"                sb_puts(&conn.head_acc, req.resp_headers.v[i].val);\n"
"                sb_puts(&conn.head_acc, \"\\r\\n\");\n"
"            }\n"
"            if (be->cors)\n"
"                sb_puts(&conn.head_acc, \"Access-Control-Allow-Origin: *\\r\\n\");\n"
"            sb_puts(&conn.head_acc, ka ? \"Connection: keep-alive\\r\\n\" : \"Connection: close\\r\\n\");\n"
"            sb_puts(&conn.head_acc, \"\\r\\n\");\n"
"            ro_be_writev_all(arg->fd, &conn.head_acc, &req.body_out);\n"
"            conn.reply_acc = req.body_out;\n"
"            __sync_add_and_fetch(&be->served, 1);\n"
"            if (be->log_on) {\n"
"                fprintf(stderr, \"%s %s %d\\n\", req.method, req.path, req.status);\n"
"                fflush(stderr);\n"
"            }\n"
"            if (!ka) break;\n"
"            continue;\n"
"        }\n"
"    respond:;\n"
"        {\n"
"            conn.head_acc.len = 0;\n"
"            if (conn.head_acc.buf) conn.head_acc.buf[0] = '\\0';\n"
"            sb_puts(&conn.head_acc, \"HTTP/1.1 \");\n"
"            ro_be_put_i64(&conn.head_acc, req.status);\n"
"            sb_putc(&conn.head_acc, ' ');\n"
"            sb_puts(&conn.head_acc, ro_be_reason(req.status));\n"
"            sb_puts(&conn.head_acc, \"\\r\\nContent-Type: \");\n"
"            sb_puts(&conn.head_acc, req.content_type[0] ? req.content_type : \"application/json\");\n"
"            sb_puts(&conn.head_acc, \"\\r\\nContent-Length: \");\n"
"            ro_be_put_i64(&conn.head_acc, (int64_t)req.body_out.len);\n"
"            sb_puts(&conn.head_acc, \"\\r\\nConnection: close\\r\\n\\r\\n\");\n"
"            ro_be_writev_all(arg->fd, &conn.head_acc, &req.body_out);\n"
"            conn.reply_acc = req.body_out;\n"
"            __sync_add_and_fetch(&be->served, 1);\n"
"            if (be->log_on && req.method[0] && req.path[0])\n"
"                fprintf(stderr, \"%s %s %d\\n\", req.method, req.path, req.status);\n"
"            break;\n"
"        }\n"
"    }\n"
"    free(conn.body_acc.buf);\n"
"    free(conn.reply_acc.buf);\n"
"    free(conn.head_acc.buf);\n"
"    close(arg->fd);\n"
"    free(arg);\n"
"    return NULL;\n"
"}\n"
"static void ro_backend_serve(RoBackend *be, int64_t port, int64_t max_requests) {\n"
"    if (port < 1 || port > 65535) ro_backend_die(\"state\", \"backend port must be between 1 and 65535\");\n"
"    signal(SIGPIPE, SIG_IGN);\n"
"    int fd = socket(AF_INET, SOCK_STREAM, 0);\n"
"    if (fd < 0) ro_backend_die(\"network\", \"could not create a socket for the backend server\");\n"
"    int one = 1;\n"
"    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);\n"
"    struct sockaddr_in addr;\n"
"    memset(&addr, 0, sizeof addr);\n"
"    addr.sin_family = AF_INET;\n"
"    addr.sin_addr.s_addr = htonl(INADDR_ANY);\n"
"    addr.sin_port = htons((unsigned short)port);\n"
"    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {\n"
"        char msg[256];\n"
"        snprintf(msg, sizeof msg, \"could not listen on port %lld: %s\",\n"
"                 (long long)port, strerror(errno));\n"
"        close(fd);\n"
"        ro_backend_die(\"network\", msg);\n"
"    }\n"
"    if (listen(fd, 256) < 0) {\n"
"        char msg[256];\n"
"        snprintf(msg, sizeof msg, \"could not listen on port %lld: %s\",\n"
"                 (long long)port, strerror(errno));\n"
"        close(fd);\n"
"        ro_backend_die(\"network\", msg);\n"
"    }\n"
"    int64_t start = be->served;\n"
"    while (max_requests < 0 || be->served - start < max_requests) {\n"
"        struct pollfd pfd;\n"
"        pfd.fd = fd;\n"
"        pfd.events = POLLIN;\n"
"        pfd.revents = 0;\n"
"        int pr = poll(&pfd, 1, 200);\n"
"        if (pr < 0) {\n"
"            if (errno == EINTR) continue;\n"
"            break;\n"
"        }\n"
"        if (pr == 0) continue;\n"
"        struct sockaddr_in peer;\n"
"        socklen_t plen = sizeof peer;\n"
"        int cfd = accept(fd, (struct sockaddr *)&peer, &plen);\n"
"        if (cfd < 0) continue;\n"
"        RoBackendConnArg *arg = xmalloc(sizeof *arg);\n"
"        arg->fd = cfd;\n"
"        arg->be = be;\n"
"        inet_ntop(AF_INET, &peer.sin_addr, arg->ip, sizeof arg->ip);\n"
"        pthread_t th;\n"
"        if (pthread_create(&th, NULL, ro_backend_conn_main, arg) == 0) {\n"
"            pthread_detach(th);\n"
"        } else {\n"
"            ro_backend_conn_main(arg);\n"
"        }\n"
"    }\n"
"    close(fd);\n"
"}\n"
"static RoBackend *ro_registry[64];\n"
"static int ro_registry_n;\n"
"static RoBackend *ro_backend_from_i64(int64_t id) {\n"
"    RoBackend *be = (RoBackend *)(intptr_t)id;\n"
"    for (int i = 0; i < ro_registry_n; i++)\n"
"        if (ro_registry[i] == be) return be;\n"
"    ro_backend_die(\"state\", \"backend expects a backend made by create_backend()\");\n"
"}\n"
"static int64_t ro_backend_create(void) {\n"
"    RoBackend *be = xmalloc(sizeof(RoBackend));\n"
"    memset(be, 0, sizeof *be);\n"
"    be->body_limit = 4 * 1024 * 1024;\n"
"    pthread_mutex_init(&be->lock, NULL);\n"
"    if (ro_registry_n < 64) ro_registry[ro_registry_n++] = be;\n"
"    return (int64_t)(intptr_t)be;\n"
"}\n"
"static _Bool ro_backend_on(RoBackend *be, const char *method, const char *pattern, void *ctx) {\n"
"    if (be->route_count >= be->route_cap) {\n"
"        be->route_cap = be->route_cap ? be->route_cap * 2 : 8;\n"
"        be->routes = xrealloc(be->routes, sizeof(RoBackendRoute) * (size_t)be->route_cap);\n"
"    }\n"
"    RoBackendRoute *rt = &be->routes[be->route_count++];\n"
"    rt->method = xstrdup2(method);\n"
"    rt->pattern = xstrdup2(pattern);\n"
"    rt->ctx = ctx;\n"
"    rt->builtin_health = 0;\n"
"    return 1;\n"
"}\n"
"static _Bool ro_backend_on_not_found(RoBackend *be, void *ctx) {\n"
"    be->not_found_ctx = ctx;\n"
"    be->has_not_found = 1;\n"
"    return 1;\n"
"}\n"
"static _Bool ro_backend_add_health_check(RoBackend *be) {\n"
"    if (be->route_count >= be->route_cap) {\n"
"        be->route_cap = be->route_cap ? be->route_cap * 2 : 8;\n"
"        be->routes = xrealloc(be->routes, sizeof(RoBackendRoute) * (size_t)be->route_cap);\n"
"    }\n"
"    RoBackendRoute *rt = &be->routes[be->route_count++];\n"
"    rt->method = xstrdup2(\"GET\");\n"
"    rt->pattern = xstrdup2(\"/health\");\n"
"    rt->ctx = NULL;\n"
"    rt->builtin_health = 1;\n"
"    return 1;\n"
"}\n"
"static _Bool ro_backend_serve_files(RoBackend *be, const char *prefix, const char *folder) {\n"
"    if (be->stat_count >= be->stat_cap) {\n"
"        be->stat_cap = be->stat_cap ? be->stat_cap * 2 : 4;\n"
"        be->statics = xrealloc(be->statics, sizeof(RoBackendStatic) * (size_t)be->stat_cap);\n"
"    }\n"
"    char *pfx = xstrdup2(prefix);\n"
"    size_t plen = strlen(pfx);\n"
"    if (plen > 1 && pfx[plen - 1] == '/') pfx[plen - 1] = '\\0';\n"
"    be->statics[be->stat_count].prefix = pfx;\n"
"    be->statics[be->stat_count].folder = xstrdup2(folder);\n"
"    be->stat_count++;\n"
"    return 1;\n"
"}\n"
"static void ro_backend_allow_any_origin(RoBackend *be) { be->cors = 1; }\n"
"static void ro_backend_log_requests(RoBackend *be) { be->log_on = 1; }\n"
"static void ro_backend_require_api_key(RoBackend *be, const char *key) {\n"
"    free(be->api_key);\n"
"    be->api_key = xstrdup2(key);\n"
"}\n"
"static void ro_backend_limit_requests(RoBackend *be, int64_t n) { be->rate_per_min = n; }\n"
"static void ro_backend_limit_body(RoBackend *be, int64_t n) { be->body_limit = n; }\n"
"static void ro_backend_listen(RoBackend *be, int64_t port) { ro_backend_serve(be, port, -1); }\n"
"static void ro_backend_serve_requests(RoBackend *be, int64_t port, int64_t count) {\n"
"    ro_backend_serve(be, port, count);\n"
"}\n"
"static RoBackendReq *ro_be_current(const char *name) {\n"
"    if (!ro_be_cur || !ro_be_cur->active) {\n"
"        char msg[512];\n"
"        snprintf(msg, sizeof msg, \"%s can only be used inside a backend handler\", name);\n"
"        ro_backend_die(\"state\", msg);\n"
"    }\n"
"    return ro_be_cur;\n"
"}\n"
"static char *ro_backend_request_method(void) { return ro_str_box(ro_be_current(\"request_method\")->method); }\n"
"static char *ro_backend_request_path(void) { return ro_str_box(ro_be_current(\"request_path\")->path); }\n"
"static char *ro_backend_request_body(void) {\n"
"    RoBackendReq *req = ro_be_current(\"request_body\");\n"
"    char *s = xmalloc(req->body_len + 1);\n"
"    if (req->body_len) memcpy(s, req->body ? req->body : \"\", req->body_len);\n"
"    s[req->body_len] = 0;\n"
"    return ro_str_box_take(s);\n"
"}\n"
"static char *ro_backend_request_ip(void) {\n"
"    RoBackendReq *req = ro_be_current(\"request_ip\");\n"
"    return ro_str_box(req->ip);\n"
"}\n"
"static char *ro_backend_request_param(const char *name) {\n"
"    const char *v = ro_be_kv_get_ci(&ro_be_current(\"request_param\")->params, name);\n"
"    return ro_str_box(v ? v : \"\");\n"
"}\n"
"static char *ro_backend_request_query(const char *name) {\n"
"    const char *v = ro_be_kv_get_ci(&ro_be_current(\"request_query\")->query, name);\n"
"    return ro_str_box(v ? v : \"\");\n"
"}\n"
"static char *ro_backend_request_query_or(const char *name, const char *fallback) {\n"
"    const char *v = ro_be_kv_get_ci(&ro_be_current(\"request_query_or\")->query, name);\n"
"    return ro_str_box(v ? v : (fallback ? fallback : \"\"));\n"
"}\n"
"static char *ro_backend_request_header(const char *name) {\n"
"    const char *v = ro_be_kv_get_ci(&ro_be_current(\"request_header\")->headers, name);\n"
"    return ro_str_box(v ? v : \"\");\n"
"}\n"
"static void ro_backend_reply_text(int64_t status, const char *text) {\n"
"    ro_be_reply_set(ro_be_current(\"reply_text\"), (int)status, \"text/plain\",\n"
"                    text, text ? strlen(text) : 0);\n"
"}\n"
"static void ro_backend_reply_json_text(int64_t status, const char *json_text) {\n"
"    ro_be_reply_set(ro_be_current(\"reply_json\"), (int)status, \"application/json\",\n"
"                    json_text, json_text ? strlen(json_text) : 0);\n"
"}\n"
"static void ro_backend_reply_error(int64_t status, const char *msg) {\n"
"    ro_be_reply_error(ro_be_current(\"reply_error\"), (int)status, msg);\n"
"}\n"
"static void ro_backend_reply_status(int64_t status) {\n"
"    const char *body = (status == 204 || status == 304) ? \"\" : ro_be_reason((int)status);\n"
"    ro_be_reply_set(ro_be_current(\"reply_status\"), (int)status, \"text/plain\", body, strlen(body));\n"
"}\n"
"static void ro_backend_reply_header(const char *name, const char *value) {\n"
"    ro_be_kv_set(&ro_be_current(\"reply_header\")->resp_headers, name, value);\n"
"}\n"
"static void ro_backend_reply_redirect(const char *location) {\n"
"    RoBackendReq *req = ro_be_current(\"reply_redirect\");\n"
"    ro_be_kv_set(&req->resp_headers, \"Location\", location);\n"
"    ro_be_reply_set(req, 302, \"text/plain\", \"Found\", 5);\n"
"}\n"
"\n";








static const char EM_MAP_PRELUDE[] =
"/* Map import (string-keyed hash map, open addressing). */\n"
"static char *ro_format_default(RoVal v);\n"
"/* Split key/hash/value arrays: probing touches the 8-byte key slots\n"
" * (8 per cache line) and compares stored hashes before any strcmp;\n"
" * values are only loaded on a hit. A single interleaved entry struct\n"
" * (~72 bytes with RoVal) made every probe step a new cache line. */\n"
"typedef struct { uint64_t hash; char *key; } RoMapEntry;\n"
"typedef struct RoMap { RoMapEntry *entries; RoVal *vals; int64_t cap, count; int64_t refcount; int is_command; char *output; } RoMap;\n"
"typedef struct RoMapKeys { char **items; int64_t count; } RoMapKeys;\n"
"static _Noreturn void ro_map_die(const char *kind, const char *msg) {\n"
"    int code = strcmp(kind, \"range\") == 0 ? 5 : 10;\n"
"    fprintf(stderr, \"error[%s]: %s\\n\", kind, msg);\n"
"    exit(code);\n"
"}\n"
"RO_INLINE uint64_t ro_map_hash(const char *s) {\n"
"    uint64_t h = 1469598103934665603ULL;\n"
"    for (const unsigned char *p = (const unsigned char *)s; *p; p++) { h ^= *p; h *= 1099511628211ULL; }\n"
"    return h;\n"
"}\n"
"static int64_t ro_map_slot(RoMap *m, const char *key, uint64_t h) {\n"
"    size_t mask = (size_t)m->cap - 1;\n"
"    size_t i = (size_t)h & mask;\n"
"    while (m->entries[i].key) {\n"
"        if (m->entries[i].key == key || (m->entries[i].hash == h && strcmp(m->entries[i].key, key) == 0)) return (int64_t)i;\n"
"        i = (i + 1) & mask;\n"
"    }\n"
"    return (int64_t)i;\n"
"}\n"
"static void ro_map_grow(RoMap *m) {\n"
"    int64_t ncap = m->cap ? m->cap * 2 : 16;\n"
"    RoMapEntry *ne = xmalloc(sizeof(RoMapEntry) * (size_t)ncap);\n"
"    memset(ne, 0, sizeof(RoMapEntry) * (size_t)ncap);\n"
"    RoVal *nv = xmalloc(sizeof(RoVal) * (size_t)ncap);\n"
"    memset(nv, 0, sizeof(RoVal) * (size_t)ncap);\n"
"    RoMapEntry *old = m->entries;\n"
"    RoVal *ov = m->vals;\n"
"    int64_t ocap = m->cap;\n"
"    m->entries = ne; m->vals = nv; m->cap = ncap; m->count = 0;\n"
"    size_t mask = (size_t)ncap - 1;\n"
"    for (int64_t i = 0; i < ocap; i++) {\n"
"        if (!old[i].key) continue;\n"
"        size_t j = (size_t)old[i].hash & mask;\n"
"        while (ne[j].key) j = (j + 1) & mask;\n"
"        ne[j] = old[i];\n"
"        nv[j] = ov[i];\n"
"        m->count++;\n"
"    }\n"
"    free(old); free(ov);\n"
"}\n"
"static RoMap *ro_make_map(void) {\n"
"    RoMap *m = xmalloc(sizeof(RoMap));\n"
"    memset(m, 0, sizeof *m);\n"
"    m->cap = 16;\n"
"    m->entries = xmalloc(sizeof(RoMapEntry) * 16);\n"
"    memset(m->entries, 0, sizeof(RoMapEntry) * 16);\n"
"    m->vals = xmalloc(sizeof(RoVal) * 16);\n"
"    memset(m->vals, 0, sizeof(RoVal) * 16);\n"
"    m->refcount = 1;\n"
"    return m;\n"
"}\n"
"static void ro_map_release(void *p) {\n"
"    RoMap *m = (RoMap *)p;\n"
"    if (!m || --m->refcount > 0) return;\n"
"    for (int64_t i = 0; i < m->cap; i++) ro_release_str(m->entries[i].key);\n"
"    free(m->entries); free(m->vals);\n"
"    free(m->output);\n"
"    free(m);\n"
"}\n"
"static _Bool ro_map_put(RoMap *m, const char *key, RoVal v) {\n"
"    if ((m->count + 1) * 10 > m->cap * 7) ro_map_grow(m);\n"
"    uint64_t h = ro_map_hash(key);\n"
"    int64_t i = ro_map_slot(m, key, h);\n"
"    int is_new = !m->entries[i].key;\n"
"    if (is_new) { m->entries[i].key = key; if (key) ro_str_retain(key); m->entries[i].hash = h; m->count++; }\n"
"    if (v.tag == 4 && v.s) ro_str_retain(v.s);\n"
"    m->vals[i] = v;\n"
"    return is_new;\n"
"}\n"
"static _Bool ro_map_put_i64(RoMap *m, const char *key, int64_t v) {\n"
"    if ((m->count + 1) * 10 > m->cap * 7) ro_map_grow(m);\n"
"    uint64_t h = ro_map_hash(key);\n"
"    int64_t i = ro_map_slot(m, key, h);\n"
"    int is_new = !m->entries[i].key;\n"
"    if (is_new) { m->entries[i].key = key; if (key) ro_str_retain(key); m->entries[i].hash = h; m->count++; }\n"
"    m->vals[i] = ro_int(v);\n"
"    return is_new;\n"
"}\n"
"static RoVal ro_map_get(RoMap *m, const char *key) {\n"
"    int64_t i = ro_map_slot(m, key, ro_map_hash(key));\n"
"    if (!m->entries[i].key) {\n"
"        char buf[640];\n"
"        snprintf(buf, sizeof buf, \"map key not found: '%s'\", key);\n"
"        ro_map_die(\"range\", buf);\n"
"    }\n"
"    if (m->vals[i].tag == 4 && m->vals[i].s) ro_str_retain(m->vals[i].s);\n"
"    return m->vals[i];\n"
"}\n"
"static RoVal ro_map_get_or(RoMap *m, const char *key, RoVal fallback) {\n"
"    int64_t i = ro_map_slot(m, key, ro_map_hash(key));\n"
"    if (!m->entries[i].key) return fallback;\n"
"    if (m->vals[i].tag == 4 && m->vals[i].s) ro_str_retain(m->vals[i].s);\n"
"    return m->vals[i];\n"
"}\n"
"RO_INLINE _Bool ro_map_has(RoMap *m, const char *key) {\n"
"    int64_t i = ro_map_slot(m, key, ro_map_hash(key));\n"
"    return m->entries[i].key != NULL;\n"
"}\n"
"static _Bool ro_map_delete(RoMap *m, const char *key) {\n"
"    uint64_t h = ro_map_hash(key);\n"
"    int64_t i = ro_map_slot(m, key, h);\n"
"    if (!m->entries[i].key) return 0;\n"
"    ro_release_str(m->entries[i].key);\n"
"    m->entries[i].key = NULL; m->entries[i].hash = 0;\n"
"    m->count--;\n"
"    size_t mask = (size_t)m->cap - 1;\n"
"    size_t j = (size_t)i;\n"
"    for (;;) {\n"
"        j = (j + 1) & mask;\n"
"        if (!m->entries[j].key) break;\n"
"        RoMapEntry e = m->entries[j];\n"
"        RoVal v = m->vals[j];\n"
"        m->entries[j].key = NULL; m->entries[j].hash = 0;\n"
"        m->count--;\n"
"        int64_t ns = ro_map_slot(m, e.key, e.hash);\n"
"        m->entries[ns] = e; m->vals[ns] = v;\n"
"        m->count++;\n"
"    }\n"
"    return 1;\n"
"}\n"
"static int64_t ro_map_len(RoMap *m) { return m->count; }\n"
"static int ro_map_key_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }\n"
"static RoMapKeys ro_map_keys(RoMap *m) {\n"
"    RoMapKeys out; out.items = NULL; out.count = 0;\n"
"    int64_t cap = 0;\n"
"    for (int64_t i = 0; i < m->cap; i++) {\n"
"        if (!m->entries[i].key) continue;\n"
"        if (out.count >= cap) { cap = cap ? cap * 2 : 8; out.items = xrealloc(out.items, sizeof(char *) * (size_t)cap); }\n"
"        out.items[out.count++] = ro_str_box_take(xstrdup2(m->entries[i].key));\n"
"    }\n"
"    if (out.count > 1) qsort(out.items, (size_t)out.count, sizeof(char *), ro_map_key_cmp);\n"
"    return out;\n"
"}\n"
"static void ro_fmt_map(StrBuf *sb, const void *m) { (void)m; sb_puts(sb, \"map\"); }\n"
"static RoVal ro_box_map(RoMap *m) {\n"
"    RoVal v; v.tag = 5; v.i = 0; v.f = 0; v.s = NULL; v.tn = \"map\";\n"
"    v.ptr = m; v.fmt = ro_fmt_map;\n"
"    return v;\n"
"}\n"
"static int64_t ro_val_as_i64(RoVal v) {\n"
"    switch (v.tag) { case 0: case 6: case 2: case 3: return v.i; case 1: return (int64_t)v.f;\n"
"        case 4: return v.s ? strtoll(v.s, NULL, 10) : 0; default: return 0; }\n"
"}\n"
"static int64_t ro_map_get_or_i64(RoMap *m, const char *key, int64_t fallback) {\n""    int64_t i = ro_map_slot(m, key, ro_map_hash(key));\n""    if (!m->entries[i].key) return fallback;\n""    return ro_val_as_i64(m->vals[i]);\n""}\n""static int64_t ro_map_get_i64(RoMap *m, const char *key) {\n""    int64_t i = ro_map_slot(m, key, ro_map_hash(key));\n""    if (!m->entries[i].key) {\n""        char buf[640];\n""        snprintf(buf, sizeof buf, \"map key not found: '%s'\", key);\n""        ro_map_die(\"range\", buf);\n""    }\n""    return ro_val_as_i64(m->vals[i]);\n""}\n"
"static double ro_val_as_f64(RoVal v) {\n"
"    switch (v.tag) { case 1: return v.f; case 0: case 6: case 2: case 3: return (double)v.i;\n"
"        case 4: return v.s ? strtod(v.s, NULL) : 0; default: return 0; }\n"
"}\n"
"static _Bool ro_val_as_bool(RoVal v) {\n"
"    switch (v.tag) { case 2: return v.i != 0; case 0: case 6: case 3: return v.i != 0;\n"
"        case 1: return v.f != 0.0; case 4: return v.s && v.s[0] != 0; default: return v.ptr != NULL; }\n"
"}\n"
"static char *ro_val_as_string(RoVal v) {\n"
"    if (v.tag == 4) { if (v.s) ro_str_retain(v.s); return v.s ? v.s : xstrdup2(\"\"); }\n"
"    return ro_format_default(v);\n"
"}\n"
"#include <sys/wait.h>\n"
"static char *ro_map_output(RoMap *m) {\n"
"    if (!m || !m->is_command) ro_map_die(\"state\", \"nmap.output needs a map_string{...} command map (rolang::import::<nmap>)\");\n"
"    if (m->output) return ro_str_box_intern(m->output);\n"
"    int64_t argc = 0;\n"
"    for (;;) { char kb[24]; snprintf(kb, sizeof kb, \"%lld\", (long long)argc); if (!ro_map_has(m, kb)) break; argc++; }\n"
"    if (argc == 0) ro_map_die(\"state\", \"map_string{} command is empty (write map_string{\\\"nmap\\\", ...})\");\n"
"    char **argv = xmalloc(sizeof(char *) * (size_t)(argc + 1));\n"
"    for (int64_t k = 0; k < argc; k++) { char kb[24]; snprintf(kb, sizeof kb, \"%lld\", (long long)k); RoVal v = ro_map_get(m, kb); argv[k] = ro_val_as_string(v); }\n"
"    argv[argc] = NULL;\n"
"    int fds[2];\n"
"    if (pipe(fds) < 0) ro_map_die(\"state\", \"could not run command\");\n"
"    pid_t pid = fork();\n"
"    if (pid == 0) { dup2(fds[1], 1); dup2(fds[1], 2); close(fds[0]); close(fds[1]); execvp(argv[0], argv); _exit(127); }\n"
"    close(fds[1]);\n"
"    char *buf = NULL; size_t len = 0, cap = 0; char chunk[4096]; ssize_t nr;\n"
"    while ((nr = read(fds[0], chunk, sizeof chunk)) > 0) { if (len + (size_t)nr + 1 > cap) { cap = (len + (size_t)nr + 1) * 2; buf = xrealloc(buf, cap); } memcpy(buf + len, chunk, (size_t)nr); len += (size_t)nr; }\n"
"    close(fds[0]);\n"
"    int status = 0; waitpid(pid, &status, 0);\n"
"    if (WIFEXITED(status) && WEXITSTATUS(status) == 127 && len == 0) { char em[640]; snprintf(em, sizeof em, \"could not run '%s' (is nmap installed?)\", argv[0]); ro_map_die(\"state\", em); }\n"
"    if (!buf) buf = xstrdup2(\"\");\n"
"    buf[len] = 0;\n"
"    m->output = buf;\n"
"    return ro_str_box_intern(m->output);\n"
"}\n"
"\n";

static void em_prelude(void) {
    FILE *prev = em_switch(g_em->f_prelude);
    fputs(EM_PRELUDE_HEAD, g_em->out);
    if (g_em->prog && g_em->prog->imported_gui) fputs(EM_GUI_PRELUDE, g_em->out);
    if (g_em->prog && g_em->prog->imported_socket) fputs(EM_SOCK_PRELUDE, g_em->out);
    if (g_em->prog && g_em->prog->imported_regex) fputs(EM_REGEX_PRELUDE, g_em->out);
    if (g_em->prog && g_em->prog->imported_uuid) fputs(EM_UUID_PRELUDE, g_em->out);
    if (g_em->prog && g_em->prog->imported_catch_error) fputs(EM_CATCH_PRELUDE, g_em->out);
    if (g_em->prog && g_em->prog->imported_compress) fputs(EM_COMPRESS_PRELUDE, g_em->out);
    if (g_em->prog && (g_em->prog->imported_http || g_em->prog->imported_request || g_em->prog->imported_backend)) fputs(EM_HTTP_PRELUDE, g_em->out);
    if (g_em->prog && g_em->prog->imported_backend) fputs(EM_BACKEND_PRELUDE, g_em->out);
    if (g_em->prog && (g_em->prog->imported_esp32 || g_em->prog->imported_flipper || g_em->prog->imported_arduino || g_em->prog->imported_raspberrypi)) fputs(EM_ESP_PRELUDE, g_em->out);
    if (g_em->prog && g_em->prog->imported_filesys) fputs(EM_FILESYS_PRELUDE, g_em->out);
    if (g_em->prog && g_em->prog->imported_ai) fputs(EM_AI_PRELUDE, g_em->out);
    /* Error kinds table (generated from ERROR_KINDS: single source). */
    fputs("static const struct { const char *name; int code; } ro_err_kinds[] = {\n", g_em->out);
    for (size_t i = 0; i < sizeof(ERROR_KINDS) / sizeof(ERROR_KINDS[0]); i++)
        fprintf(g_em->out, "    { \"%s\", %d },\n", ERROR_KINDS[i].name, ERROR_KINDS[i].code);
    fputs("};\n"
          "static int ro_err_code(const char *kind) {\n"
          "    for (size_t i = 0; i < sizeof(ro_err_kinds)/sizeof(ro_err_kinds[0]); i++)\n"
          "        if (strcmp(kind, ro_err_kinds[i].name) == 0) return ro_err_kinds[i].code;\n"
          "    return 1;\n"
          "}\n"
          "static _Noreturn void ro_fatal(const char *kind, const char *msg) {\n"
          "    fprintf(stderr, \"error[%s]: %s\\n\", kind, msg); exit(ro_err_code(kind));\n"
          "}\n"
          "static _Noreturn void ro_fatal_result(const char *kind, const char *msg) { ro_fatal(kind ? kind : \"unknown\", msg ? msg : \"error\"); }\n"
          "static _Noreturn void ro_fatal_range(const char *msg) { ro_fatal(\"range\", msg); }\n"
          "static _Noreturn void ro_index_err(int64_t idx, int64_t len) {\n"
          "    fprintf(stderr, \"error[range]: index %lld out of bounds for array of length %lld\\n\", (long long)idx, (long long)len); exit(5);\n"
          "}\n"
          "static _Noreturn void ro_fmt_die(const char *msg) { fprintf(stderr, \"prt_: %s\\n\", msg); exit(1); }\n"
          "static _Noreturn void ro_fmt_die_at(const char *file, int line, const char *msg) { fprintf(stderr, \"%s:%d: error: prt_: %s\\n\", file, line, msg); exit(1); }\n"
          "static char *ro_strcat(const char *a, const char *b) {\n"
          "    size_t na = strlen(a), nb = strlen(b); RoStrHdr *h = xmalloc(sizeof(RoStrHdr) + na + nb + 1); h->refcount = 1; h->len = (int64_t)(na + nb); h->cap = (int64_t)(na + nb); h->cplen = -1;\n"
          "    memcpy(h->data, a, na); memcpy(h->data + na, b, nb + 1); return h->data;\n"
          "}\n"
          "static int ro_utf8_decode(const char *s, size_t *adv) {\n"
          "    unsigned char c = (unsigned char)*s;\n"
          "    if (c < 0x80) { *adv = 1; return c; }\n"
          "    if ((c & 0xE0) == 0xC0 && c >= 0xC2) { unsigned char c1 = (unsigned char)s[1]; if ((c1 & 0xC0) == 0x80) { *adv = 2; return ((c & 0x1F) << 6) | (c1 & 0x3F); } }\n"
          "    else if ((c & 0xF0) == 0xE0) { unsigned char c1 = (unsigned char)s[1], c2 = (unsigned char)s[2]; if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80) { int cp = ((c & 0x0F) << 12) | ((c1 & 0x3F) << 6) | (c2 & 0x3F); if (cp >= 0x800) { *adv = 3; return cp; } } }\n"
          "    else if ((c & 0xF8) == 0xF0 && c <= 0xF4) { unsigned char c1 = (unsigned char)s[1], c2 = (unsigned char)s[2], c3 = (unsigned char)s[3]; if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80 && (c3 & 0xC0) == 0x80) { int cp = ((c & 0x07) << 18) | ((c1 & 0x3F) << 12) | ((c2 & 0x3F) << 6) | (c3 & 0x3F); if (cp >= 0x10000 && cp <= 0x10FFFF) { *adv = 4; return cp; } } }\n"
          "    *adv = 1; return 0xFFFD;\n"
          "}\n"
          "static int64_t ro_utf8_len(const char *s) { if (!s) return 0; size_t blen = strlen(s); const unsigned char *p = (const unsigned char *)s; const unsigned char *end = p + blen; while (p + 8 <= end) { uint64_t w; memcpy(&w, p, 8); if (w & 0x8080808080808080ULL) break; p += 8; } while (p < end && *p < 0x80) p++; if (p == end) return (int64_t)blen; int64_t n = (int64_t)(p - (const unsigned char *)s); while (*p) { size_t a; ro_utf8_decode((const char *)p, &a); p += a; n++; } return n; }\n"
          "static int ro_utf8_is_ascii(const char *s) { if (!s) return 1; size_t blen = strlen(s); const unsigned char *p = (const unsigned char *)s; const unsigned char *end = p + blen; while (p + 8 <= end) { uint64_t w; memcpy(&w, p, 8); if (w & 0x8080808080808080ULL) return 0; p += 8; } while (p < end) { if (*p >= 0x80) return 0; p++; } return 1; }\n"
          "/* Cached codepoint length of a boxed string: computed once into\n"
          " * the header, then O(1) — .len and index bounds stop rescanning. */\n"
          "RO_INLINE int64_t ro_str_cplen(char *s) { if (!s) return 0; RoStrHdr *h = (RoStrHdr *)((char *)s - sizeof(RoStrHdr)); if (h->cplen >= 0) return h->cplen; h->cplen = ro_utf8_len(s); return h->cplen; }\n"
          "/* `s += t` for compiled code: consume the caller's reference to s.\n"
          " * Sole owner (refcount 1, or 2 when t aliases s itself): grow in\n"
          " * place with doubling capacity — amortized O(1) per append instead\n"
          " * of recopying the whole string every iteration. Otherwise fall\n"
          " * back to a fresh concat. Mirrors the interpreter fast path. */\n"
          "static char *ro_str_append_owned(char *s, const char *t) {\n"
          "    if (!s) return ro_str_box(t);\n"
          "    RoStrHdr *h = (RoStrHdr *)((char *)s - sizeof(RoStrHdr));\n"
          "    int self_alias = (t == s);\n"
          "    if (h->refcount - (self_alias ? 1 : 0) != 1) { char *r = ro_strcat(s, t); ro_release_str(s); return r; }\n"
          "    size_t tl = t ? strlen(t) : 0;\n"
          "    int64_t oc = ro_str_cplen(s);\n"
          "    int64_t tc = self_alias ? oc : ro_str_cplen((char *)t);\n"
          "    int64_t toff = self_alias ? h->len : -1;\n"
          "    if (h->len + (int64_t)tl > h->cap) {\n"
          "        int64_t ncap = (h->len + (int64_t)tl) * 2 + 16;\n"
          "        h = xrealloc(h, sizeof(RoStrHdr) + (size_t)ncap + 1); h->cap = ncap;\n"
          "    }\n"
          "    memcpy(h->data + h->len, self_alias ? h->data + toff : t, tl);\n"
          "    h->len += (int64_t)tl; h->cplen = oc + tc; h->data[h->len] = 0;\n"
          "    return h->data;\n"
          "}\n"
          "static size_t ro_utf8_prefix(const char *s, int64_t n) { size_t b = 0; int64_t i = 0; while (s[b] && i < n) { size_t a; ro_utf8_decode(s + b, &a); b += a; i++; } return b; }\n"
          "static int64_t ro_utf8_at(const char *s, int64_t idx) { const char *p = s; size_t a; int cp = 0xFFFD; for (int64_t i = 0; i <= idx && *p; i++) { cp = ro_utf8_decode(p, &a); p += a; } return cp; }\n"
          "static void ro_slice_err(int64_t a, int64_t b, int64_t n, const char *what) { fprintf(stderr, \"error[range]: slice %lld..%lld out of bounds for %s of length %lld\\n\", (long long)a, (long long)b, what, (long long)n); exit(5); }\n"
          "static char *ro_str_slice(const char *s, int64_t a, int64_t b) {\n"
          "    int64_t n = ro_str_cplen(s);\n"
          "    if (a < 0 || b < a || b > n) ro_slice_err(a, b, n, \"string\");\n"
          "    RoStrHdr *hh = (RoStrHdr *)((char *)s - sizeof(RoStrHdr));\n"
          "    size_t b0, b1;\n"
          "    if (hh->cplen == hh->len) { b0 = (size_t)a; b1 = (size_t)b; }\n"
          "    else { b0 = ro_utf8_prefix(s, a); b1 = ro_utf8_prefix(s, b); }\n"
          "    char *o = xmalloc(b1 - b0 + 1); memcpy(o, s + b0, b1 - b0); o[b1 - b0] = 0; return ro_str_box_take(o);\n"
          "}\n"
          "static int64_t ro_byte_at(const char *s, int64_t idx) {\n"
"    int64_t len = ((RoStrHdr *)((char *)s - sizeof(RoStrHdr)))->len;\n"
"    if (idx < 0 || idx >= (int64_t)len) {\n"
"        fprintf(stderr, \"error[range]: byte index %lld out of bounds for string of length %lld bytes\\n\", (long long)idx, (long long)len);\n"
"        exit(5);\n"
"    }\n"
"    return (int64_t)(unsigned char)s[idx];\n"
"}\n"
"static int64_t ro_find_byte(const char *s, const char *sub, int64_t from) {\n"
"    int64_t len = ((RoStrHdr *)((char *)s - sizeof(RoStrHdr)))->len;\n"
"    if (from < 0 || from > (int64_t)len) {\n"
"        fprintf(stderr, \"error[range]: byte index %lld out of bounds for string of length %lld bytes\\n\", (long long)from, (long long)len);\n"
"        exit(5);\n"
"    }\n"
"    if (((RoStrHdr *)((char *)sub - sizeof(RoStrHdr)))->len == 1) {\n"
"        const char *sp = s + from, *se = s + len;\n"
"        const char *sl = sp + 240 < se ? sp + 240 : se;\n"
"        uint64_t bc = (uint64_t)(unsigned char)sub[0] * 0x0101010101010101ULL;\n"
"        while (sp + 8 <= sl) { uint64_t w; memcpy(&w, sp, 8); uint64_t x = w ^ bc; if ((x - 0x0101010101010101ULL) & ~x & 0x8080808080808080ULL) break; sp += 8; }\n"
"        while (sp < sl && (unsigned char)*sp != (unsigned char)sub[0]) sp++;\n"
"        if (sp < sl) return (int64_t)(sp - s);\n"
"        if (sp >= se) return -1;\n"
"        const char *hit1 = memchr(sp, (unsigned char)sub[0], (size_t)(se - sp));\n"
"        return hit1 ? (int64_t)(hit1 - s) : -1;\n"
"    }\n"
"    const char *hit = strstr(s + from, sub);\n"
"    return hit ? (int64_t)(hit - s) : -1;\n"
"}\n"
"static char *ro_byte_slice(const char *s, int64_t a, int64_t b) {\n"
"    int64_t len = ((RoStrHdr *)((char *)s - sizeof(RoStrHdr)))->len;\n"
"    if (a < 0 || b < a || b > (int64_t)len) {\n"
"        fprintf(stderr, \"error[range]: byte slice %lld..%lld out of bounds for string of byte length %lld\\n\", (long long)a, (long long)b, (long long)len);\n"
"        exit(5);\n"
"    }\n"
"    RoStrHdr *oh = xmalloc(sizeof(RoStrHdr) + (size_t)(b - a) + 1); oh->refcount = 1; oh->len = b - a; oh->cap = b - a; oh->cplen = -1;\n"
"    memcpy(oh->data, s + a, (size_t)(b - a)); oh->data[b - a] = 0; return oh->data;\n"
"}\n"
"static char *ro_str_trim(const char *s, int mode) {\n"
          "    const char *b0p = s;\n"
          "    if (mode != 2) while (*b0p) { size_t adv; int64_t cp = ro_utf8_decode(b0p, &adv); if (cp != ' ' && cp != 9 && cp != 10 && cp != 13) break; b0p += adv; }\n"
          "    const char *b1p = s + strlen(s);\n"
          "    if (mode != 1) { const char *q = s; const char *last = b0p; int any = 0;\n"
          "        while (*q) { size_t adv; int64_t cp = ro_utf8_decode(q, &adv); q += adv; if (cp != ' ' && cp != 9 && cp != 10 && cp != 13) { last = q; any = 1; } }\n"
          "        b1p = any ? last : b0p; }\n"
          "    char *o = xmalloc((size_t)(b1p - b0p) + 1); memcpy(o, b0p, (size_t)(b1p - b0p)); o[b1p - b0p] = 0;\n"
          "    return ro_str_box_take(o);\n"
          "}\n"
          "static char *ro_str_case(const char *s, int upper) {\n"
          "    StrBuf sb = {0}; const char *p = s;\n"
          "    while (*p) { size_t a; int cp = ro_utf8_decode(p, &a);\n"
          "        if (upper && cp >= 'a' && cp <= 'z') cp -= 32;\n"
          "        if (!upper && cp >= 'A' && cp <= 'Z') cp += 32;\n"
          "        if (cp < 0x80) sb_putc(&sb, (char)cp);\n"
          "        else if (cp < 0x800) { sb_putc(&sb, (char)(0xC0 | (cp >> 6))); sb_putc(&sb, (char)(0x80 | (cp & 0x3F))); }\n"
          "        else if (cp < 0x10000) { sb_putc(&sb, (char)(0xE0 | (cp >> 12))); sb_putc(&sb, (char)(0x80 | ((cp >> 6) & 0x3F))); sb_putc(&sb, (char)(0x80 | (cp & 0x3F))); }\n"
          "        else { sb_putc(&sb, (char)(0xF0 | (cp >> 18))); sb_putc(&sb, (char)(0x80 | ((cp >> 12) & 0x3F))); sb_putc(&sb, (char)(0x80 | ((cp >> 6) & 0x3F))); sb_putc(&sb, (char)(0x80 | (cp & 0x3F))); }\n"
          "        p += a; }\n"
          "    return ro_str_box_take(sb.buf ? sb.buf : xstrdup2(\"\"));\n"
          "}\n"
          "static int ro_str_contains_at(const char *s, const char *nd, int64_t at) {\n"
"    size_t off = ro_utf8_prefix(s, at);\n"
"    return memcmp(s + off, nd, strlen(nd)) == 0;\n"
"}\n"
"static int ro_str_contains(const char *s, const char *nd) {\n"
"    return nd[0] == 0 || strstr(s, nd) != NULL;\n"
"}\n"
"static char *ro_str_replace(const char *s, const char *from, const char *to) {\n"
"    StrBuf sb = {0};\n"
"    if (from[0] == 0) { sb_puts(&sb, s); return ro_str_box_take(sb.buf ? sb.buf : xstrdup2(\"\")); }\n"
"    const char *cursor = s; const char *hit; size_t flen_b = strlen(from);\n"
"    while ((hit = strstr(cursor, from)) != NULL) {\n"
"        sb_putn(&sb, cursor, (size_t)(hit - cursor));\n"
"        sb_puts(&sb, to);\n"
"        cursor = hit + flen_b;\n"
"    }\n"
"    sb_puts(&sb, cursor);\n"
"    return ro_str_box_take(sb.buf ? sb.buf : xstrdup2(\"\"));\n"
"}\n"
"static struct Arr_string *ro_str_split(const char *s, int64_t sep);\n"
          "static char *ro_chr_str(int64_t cp) {\n"
          "    if (cp < 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) { fprintf(stderr, \"error[range]: chr(%lld) is not a valid codepoint\\n\", (long long)cp); exit(5); }\n"
          "    char *s = xmalloc(5); unsigned char *p = (unsigned char *)s;\n"
          "    if (cp < 0x80) { p[0] = (unsigned char)cp; p[1] = 0; }\n"
          "    else if (cp < 0x800) { p[0] = 0xC0 | (cp >> 6); p[1] = 0x80 | (cp & 0x3F); p[2] = 0; }\n"
          "    else if (cp < 0x10000) { p[0] = 0xE0 | (cp >> 12); p[1] = 0x80 | ((cp >> 6) & 0x3F); p[2] = 0x80 | (cp & 0x3F); p[3] = 0; }\n"
          "    else { p[0] = 0xF0 | (cp >> 18); p[1] = 0x80 | ((cp >> 12) & 0x3F); p[2] = 0x80 | ((cp >> 6) & 0x3F); p[3] = 0x80 | (cp & 0x3F); p[4] = 0; }\n"
          "    return ro_str_box_take(s);\n"
          "}\n"
          "static int64_t ro_str_index(char *s, int64_t idx) {\n"
          "    RoStrHdr *h = (RoStrHdr *)((char *)s - sizeof(RoStrHdr));\n"
          "    int64_t total = ro_str_cplen(s);\n"
          "    if (idx < 0 || idx >= total) { fprintf(stderr, \"error[range]: index %lld out of bounds for string of length %lld\\n\", (long long)idx, (long long)total); exit(5); }\n"
          "    if (h->cplen == h->len) return (unsigned char)s[idx];\n"
          "    const char *p = s; size_t adv; int cp = 0xFFFD;\n"
          "    for (int64_t i = 0; i <= idx; i++) { cp = ro_utf8_decode(p, &adv); p += adv; }\n"
          "    return cp;\n"
          "}\n"
          "static _Noreturn void ro_divzero(void) { ro_fatal(\"divzero\", \"division by zero\"); }\n"
          "static _Thread_local int64_t ro_depth;\n"
          "static _Noreturn void ro_depth_die(const char *name) { fprintf(stderr, \"runtime error: call stack too deep (infinite recursion in '%s'?)\\n\", name); exit(1); }\n"
          "static void ro_depth_enter(const char *name) {\n"
          "    if (++ro_depth > 1000) ro_depth_die(name);\n"
          "}\n"
          "static void ro_depth_leave(void) { ro_depth--; }\n"
          "static uint64_t ro_div_u64(uint64_t a, uint64_t b) { if (b == 0) ro_divzero(); return a / b; }\n"
          "static uint64_t ro_mod_u64(uint64_t a, uint64_t b) { if (b == 0) ro_divzero(); return a % b; }\n"
          "static int64_t ro_div_i64(int64_t a, int64_t b) { if (b == 0) ro_divzero(); if (a == INT64_MIN && b == -1) return INT64_MIN; return a / b; }\n"
          "static double ro_div_f64(double a, double b) { if (b == 0.0) ro_divzero(); return a / b; }\n"
          "static int64_t ro_mod_i64(int64_t a, int64_t b) { if (b == 0) ro_divzero(); if (a == INT64_MIN && b == -1) return 0; return a % b; }\n"
          "static int ro_cmp_i8(const void *a, const void *b) { int8_t x = *(const int8_t *)a; int8_t y = *(const int8_t *)b; return (x > y) - (x < y); }\n"
          "static void ro_sort_i8(int8_t *a, int64_t n) { if (n > 1) qsort(a, (size_t)n, sizeof(int8_t), ro_cmp_i8); }\n"
          "static int ro_cmp_i16(const void *a, const void *b) { int16_t x = *(const int16_t *)a; int16_t y = *(const int16_t *)b; return (x > y) - (x < y); }\n"
          "static void ro_sort_i16(int16_t *a, int64_t n) { if (n > 1) qsort(a, (size_t)n, sizeof(int16_t), ro_cmp_i16); }\n"
          "static int ro_cmp_i32(const void *a, const void *b) { int32_t x = *(const int32_t *)a; int32_t y = *(const int32_t *)b; return (x > y) - (x < y); }\n"
          "static void ro_sort_i32(int32_t *a, int64_t n) { if (n > 1) qsort(a, (size_t)n, sizeof(int32_t), ro_cmp_i32); }\n"
          "static int ro_cmp_i64(const void *a, const void *b) { int64_t x = *(const int64_t *)a; int64_t y = *(const int64_t *)b; return (x > y) - (x < y); }\n"
          "static void ro_sort_i64(int64_t *a, int64_t n) { if (n > 1) qsort(a, (size_t)n, sizeof(int64_t), ro_cmp_i64); }\n"
          "static int ro_cmp_u8(const void *a, const void *b) { uint8_t x = *(const uint8_t *)a; uint8_t y = *(const uint8_t *)b; return (x > y) - (x < y); }\n"
          "static void ro_sort_u8(uint8_t *a, int64_t n) { if (n > 1) qsort(a, (size_t)n, sizeof(uint8_t), ro_cmp_u8); }\n"
          "static int ro_cmp_u16(const void *a, const void *b) { uint16_t x = *(const uint16_t *)a; uint16_t y = *(const uint16_t *)b; return (x > y) - (x < y); }\n"
          "static void ro_sort_u16(uint16_t *a, int64_t n) { if (n > 1) qsort(a, (size_t)n, sizeof(uint16_t), ro_cmp_u16); }\n"
          "static int ro_cmp_u32(const void *a, const void *b) { uint32_t x = *(const uint32_t *)a; uint32_t y = *(const uint32_t *)b; return (x > y) - (x < y); }\n"
          "static void ro_sort_u32(uint32_t *a, int64_t n) { if (n > 1) qsort(a, (size_t)n, sizeof(uint32_t), ro_cmp_u32); }\n"
          "static int ro_cmp_u64(const void *a, const void *b) { uint64_t x = *(const uint64_t *)a; uint64_t y = *(const uint64_t *)b; return (x > y) - (x < y); }\n"
          "static void ro_sort_u64(uint64_t *a, int64_t n) { if (n > 1) qsort(a, (size_t)n, sizeof(uint64_t), ro_cmp_u64); }\n"
          "static int ro_cmp_bool(const void *a, const void *b) { _Bool x = *(const _Bool *)a; _Bool y = *(const _Bool *)b; return (x > y) - (x < y); }\n"
          "static void ro_sort_bool(_Bool *a, int64_t n) { if (n > 1) qsort(a, (size_t)n, sizeof(_Bool), ro_cmp_bool); }\n"
          "static int ro_cmp_f64(const void *a, const void *b) { double x = *(const double *)a; double y = *(const double *)b; int xn = isnan(x); int yn = isnan(y); if (xn || yn) return xn ? (yn ? 0 : 1) : -1; return (x > y) - (x < y); }\n"
          "static void ro_sort_f64(double *a, int64_t n) { if (n > 1) qsort(a, (size_t)n, sizeof(double), ro_cmp_f64); }\n"
          "static int ro_cmp_f32(const void *a, const void *b) { float x = *(const float *)a; float y = *(const float *)b; int xn = isnan(x); int yn = isnan(y); if (xn || yn) return xn ? (yn ? 0 : 1) : -1; return (x > y) - (x < y); }\n"
          "static void ro_sort_f32(float *a, int64_t n) { if (n > 1) qsort(a, (size_t)n, sizeof(float), ro_cmp_f32); }\n"
          "static int ro_cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }\n"
          "static void ro_sort_str(char **a, int64_t n) { if (n > 1) qsort(a, (size_t)n, sizeof(char *), ro_cmp_str); }\n"
          "static void ro_arr_reverse(void *elems, int64_t n, size_t esz) {\n"
          "    char *e = elems;\n"
          "    for (int64_t i = 0, j = n - 1; i < j; i++, j--) {\n"
          "        char tmp[16];\n"
          "        memcpy(tmp, e + (size_t)i * esz, esz);\n"
          "        memcpy(e + (size_t)i * esz, e + (size_t)j * esz, esz);\n"
          "        memcpy(e + (size_t)j * esz, tmp, esz);\n"
          "    }\n"
          "}\n"
          "static _Bool ro_arr_contains(const void *elems, int64_t n, size_t esz, const void *needle) {\n"
          "    const char *e = elems;\n"
          "    for (int64_t i = 0; i < n; i++) if (!memcmp(e + (size_t)i * esz, needle, esz)) return 1;\n"
          "    return 0;\n"
          "}\n"
          "static _Bool ro_arr_contains_str(char **elems, int64_t n, const char *needle) {\n"
          "    for (int64_t i = 0; i < n; i++) if (!strcmp(elems[i], needle)) return 1;\n"
          "    return 0;\n"
          "}\n"
          "static char *ro_str_repeat(const char *s, int64_t n) {\n"
          "    if (n < 0) { fprintf(stderr, \"error[range]: repeat count %lld is negative\\n\", (long long)n); exit(5); }\n"
          "    size_t len = ((RoStrHdr *)((char *)s - sizeof(RoStrHdr)))->len;\n"
          "    RoStrHdr *h = xmalloc(sizeof(RoStrHdr) + len * (size_t)n + 1);\n"
          "    h->refcount = 1; h->len = (int64_t)(len * (size_t)n); h->cap = (int64_t)(len * (size_t)n); h->cplen = -1;\n"
          "    for (int64_t i = 0; i < n; i++) memcpy(h->data + (size_t)i * len, s, len);\n"
          "    h->data[len * (size_t)n] = 0;\n"
          "    return h->data;\n"
          "}\n"
          "static int64_t ro_abs_i64(int64_t x) { return x < 0 ? (int64_t)(0ULL - (uint64_t)x) : x; }\n"
          "static int64_t ro_min_i64(int64_t a, int64_t b) { return a < b ? a : b; }\n"
          "static int64_t ro_max_i64(int64_t a, int64_t b) { return a > b ? a : b; }\n"
          "static uint64_t ro_min_u64(uint64_t a, uint64_t b) { return a < b ? a : b; }\n"
          "static uint64_t ro_max_u64(uint64_t a, uint64_t b) { return a > b ? a : b; }\n"
          "static double ro_min_f64(double a, double b) { return fmin(a, b); }\n"
          "static double ro_max_f64(double a, double b) { return fmax(a, b); }\n"
          "static double ro_mod_f64(double a, double b) { if (b == 0.0) ro_divzero(); return fmod(a, b); }\n"
          "static void ro_arr_push(void **elems, int64_t *count, int64_t *cap, size_t esz, const void *v) {\n"
          "    if (*count >= *cap) { *cap = *cap ? *cap * 2 : 8; *elems = xrealloc(*elems, (size_t)(*cap) * esz); }\n"
          "    memcpy((char *)*elems + (size_t)(*count) * esz, v, esz); (*count)++;\n"
          "}\n"
          "static void ro_arr_set(void **elems, int64_t count, int64_t idx, const void *v, size_t esz) {\n"
          "    if (idx < 0 || idx >= count) ro_index_err(idx, count);\n"
          "    memcpy((char *)*elems + (size_t)idx * esz, v, esz);\n"
          "}\n"
          "\n"
          "/* Scalar element formatters */\n"
          "static void ro_fmt_i64(StrBuf *sb, const int64_t *v) {\n"
          "    char tmp[24]; int n = 0;\n"
          "    uint64_t x = *v < 0 ? (uint64_t)(0ULL - (uint64_t)*v) : (uint64_t)*v;\n"
          "    do { tmp[n++] = (char)('0' + (x % 10)); x /= 10; } while (x);\n"
          "    if (*v < 0) sb_putc(sb, '-');\n"
          "    while (n) sb_putc(sb, tmp[--n]);\n"
          "}\n"
          "static void ro_fmt_u64(StrBuf *sb, const uint64_t *v) {\n"
          "    char tmp[24]; int n = 0;\n"
          "    uint64_t x = *v;\n"
          "    do { tmp[n++] = (char)('0' + (x % 10)); x /= 10; } while (x);\n"
          "    while (n) sb_putc(sb, tmp[--n]);\n"
          "}\n"
          "static void ro_fmt_i8(StrBuf *sb, const int8_t *v) { int64_t x = *v; ro_fmt_i64(sb, &x); }\n"
          "static void ro_fmt_u8(StrBuf *sb, const uint8_t *v) { uint64_t x = *v; ro_fmt_u64(sb, &x); }\n"
          "static void ro_fmt_i16(StrBuf *sb, const int16_t *v) { int64_t x = *v; ro_fmt_i64(sb, &x); }\n"
          "static void ro_fmt_u16(StrBuf *sb, const uint16_t *v) { uint64_t x = *v; ro_fmt_u64(sb, &x); }\n"
          "static void ro_fmt_i32(StrBuf *sb, const int32_t *v) { int64_t x = *v; ro_fmt_i64(sb, &x); }\n"
          "static void ro_fmt_u32(StrBuf *sb, const uint32_t *v) { uint64_t x = *v; ro_fmt_u64(sb, &x); }\n"
          "static void ro_fmt_f32(StrBuf *sb, const float *v) { char b[64]; snprintf(b, sizeof b, \"%.15g\", (double)*v); sb_puts(sb, b); }\n"
          "static void ro_fmt_f64(StrBuf *sb, const double *v) { char b[64]; snprintf(b, sizeof b, \"%.15g\", *v); sb_puts(sb, b); }\n"
          "static void ro_fmt_bool(StrBuf *sb, const _Bool *v) { sb_puts(sb, *v ? \"true\" : \"false\"); }\n"
          "static void ro_fmt_char(StrBuf *sb, const int64_t *v) {\n"
          "    int64_t cp = *v;\n"
          "    if (cp < 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;\n"
          "    if (cp < 0x80) sb_putc(sb, (char)cp);\n"
          "    else if (cp < 0x800) { sb_putc(sb, (char)(0xC0 | (cp >> 6))); sb_putc(sb, (char)(0x80 | (cp & 0x3F))); }\n"
          "    else if (cp < 0x10000) { sb_putc(sb, (char)(0xE0 | (cp >> 12))); sb_putc(sb, (char)(0x80 | ((cp >> 6) & 0x3F))); sb_putc(sb, (char)(0x80 | (cp & 0x3F))); }\n"
          "    else { sb_putc(sb, (char)(0xF0 | (cp >> 18))); sb_putc(sb, (char)(0x80 | ((cp >> 12) & 0x3F))); sb_putc(sb, (char)(0x80 | ((cp >> 6) & 0x3F))); sb_putc(sb, (char)(0x80 | (cp & 0x3F))); }\n"
          "}\n"
          "static void ro_fmt_str(StrBuf *sb, char *const *v) { sb_puts(sb, *v ? *v : \"\"); }\n"
          "\n"
          "typedef struct RoVal { int tag; int64_t i; double f; char *s; const char *tn; const void *ptr; void (*fmt)(StrBuf *, const void *); } RoVal;\n"
          "static RoVal ro_int(int64_t v) { RoVal r; r.tag = 0; r.i = v; r.f = 0; r.s = NULL; r.tn = \"i64\"; return r; }\n"
          "static RoVal ro_uint(uint64_t v) { RoVal r; r.tag = 6; r.i = (int64_t)v; r.f = 0; r.s = NULL; r.tn = \"u64\"; return r; }\n"
          "static RoVal ro_flt(double v) { RoVal r; r.tag = 1; r.i = 0; r.f = v; r.s = NULL; r.tn = \"f64\"; return r; }\n"
          "static RoVal ro_bool(int v) { RoVal r; r.tag = 2; r.i = v ? 1 : 0; r.f = 0; r.s = NULL; r.tn = \"bool\"; return r; }\n"
          "static RoVal ro_chr(int64_t v) { RoVal r; r.tag = 3; r.i = v; r.f = 0; r.s = NULL; r.tn = \"char\"; return r; }\n"
          "static void ro_fmt_gencl(StrBuf *sb, const void *c) { (void)c; sb_puts(sb, \"<closure>\"); }\n"
          "static RoVal ro_box_gencl(void *p) { RoVal r; r.tag = 5; r.i = 0; r.f = 0; r.s = NULL; r.tn = \"<closure>\"; r.ptr = p; r.fmt = ro_fmt_gencl; return r; }\n"
          "static RoVal ro_str(char *v) { RoVal r; r.tag = 4; r.i = 0; r.f = 0; r.s = v ? v : xstrdup2(\"\"); r.tn = \"string\"; return r; }\n",
          g_em->out);
    if (g_em->prog && g_em->prog->imported_sql) fputs(EM_SQL_PRELUDE, g_em->out);
    if (g_em->prog && g_em->prog->imported_hashit) fputs(EM_HASHIT_PRELUDE, g_em->out);
    if (g_em->prog && (g_em->prog->imported_json || g_em->prog->imported_request || g_em->prog->imported_concurrency || g_em->prog->imported_time || g_em->prog->imported_backend || g_em->prog->imported_data_file_system || em_prog_mentions_json())) fputs(EM_JSON_PRELUDE, g_em->out);
    if (g_em->prog && (g_em->prog->imported_map || g_em->prog->imported_nmap)) fputs(EM_MAP_PRELUDE, g_em->out);
    if (g_em->prog && g_em->prog->imported_data_file_system) fputs(EM_DATA_PRELUDE, g_em->out);
    if (g_em->prog && g_em->prog->imported_request) {
        fprintf(g_em->out, "#define RO_REQ_UA \"rolang-request/%s\"\n", ROLANG_VERSION);
        fputs(EM_REQUEST_PRELUDE, g_em->out);
    }
    if (g_em->prog && (g_em->prog->imported_concurrency || g_em->prog->imported_time || em_prog_mentions_conc())) fputs(EM_CONC_PRELUDE, g_em->out);
    if (g_em->prog && g_em->prog->imported_time) fputs(EM_TIME_PRELUDE, g_em->out);
    if (g_em->prog && (g_em->prog->imported_wifi || g_em->prog->imported_blues)) fputs(EM_WIRELESS_PRELUDE, g_em->out);
    if (g_em->prog && g_em->prog->imported_flipper) fputs(EM_FLIP_PRELUDE, g_em->out);
    if (g_em->prog && g_em->prog->imported_code) fputs(EM_CODE_PRELUDE, g_em->out);
    if (g_em->prog && g_em->prog->imported_systemproc) fputs(EM_SYSPROC_PRELUDE, g_em->out);
    /* The formatter proper. */
    fputs(
          "typedef struct { int alt, zero_pad, width, prec; char type; } RoFmtSpec;\n"
          "static void ro_fmt_radix(StrBuf *sb, uint64_t mag, int neg, int base, int upper, int alt) {\n"
          "    const char *digits = upper ? \"0123456789ABCDEF\" : \"0123456789abcdef\";\n"
          "    char tmp[80]; int n = 0;\n"
          "    if (mag == 0) tmp[n++] = '0';\n"
          "    while (mag) { tmp[n++] = digits[mag % (uint64_t)base]; mag /= (uint64_t)base; }\n"
          "    if (neg) sb_putc(sb, '-');\n"
          "    if (alt) { if (base == 16) sb_puts(sb, upper ? \"0X\" : \"0x\"); else if (base == 2) sb_puts(sb, \"0b\"); else if (base == 8) sb_puts(sb, \"0o\"); }\n"
          "    for (int i2 = n - 1; i2 >= 0; i2--) sb_putc(sb, tmp[i2]);\n"
          "}\n"
          "/* Signed hex into a caller buffer (sign+magnitude, like ro_fmt_radix):\n"
          " * used by the snprintf fast path for signed {:x} placeholders. */\n"
          "static int ro_fmt_hex_i64(char *out, int64_t v, int upper, int alt, int prec) {\n"
          "    char tmp[32]; int n = 0; int neg = v < 0;\n"
          "    uint64_t mag = neg ? (uint64_t)(-(v + 1)) + 1 : (uint64_t)v;\n"
          "    const char *digits = upper ? \"0123456789ABCDEF\" : \"0123456789abcdef\";\n"
          "    if (!mag) tmp[n++] = '0';\n"
          "    while (mag) { tmp[n++] = digits[mag & 15]; mag >>= 4; }\n"
          "    char *p = out;\n"
          "    if (neg) *p++ = '-';\n"
          "    if (alt) { *p++ = '0'; *p++ = upper ? 'X' : 'x'; }\n"
          "    for (int z = prec > n ? prec - n : 0; z > 0; z--) *p++ = '0';\n"
          "    while (n) *p++ = tmp[--n];\n"
          "    *p = 0;\n"
          "    return (int)(p - out);\n"
          "}\n"
          "/* Integer field formatting for the snprintf-free fast print path:\n"
          " * mirrors ro_format_with_spec + sb_put_padded for integers exactly\n"
          " * (sign+magnitude radix, precision = min digits, zero-pad after\n"
          " * sign/prefix, space-pad left). Returns field length. */\n"
          "RO_INLINE int ro_fmt_int_field(char *out, uint64_t mag, int neg, int hex, int upper, int alt, int zero, int width, int prec) {\n"
          "    char rev[32]; int nd = 0;\n"
          "    const char *digits = upper ? \"0123456789ABCDEF\" : \"0123456789abcdef\";\n"
          "    int base = hex ? 16 : 10;\n"
          "    if (!mag) rev[nd++] = '0';\n"
          "    while (mag) { rev[nd++] = digits[mag % (uint64_t)base]; mag /= (uint64_t)base; }\n"
          "    int sign = neg ? 1 : 0;\n"
          "    int prefix = (hex && alt) ? 2 : 0;\n"
          "    int dlen = prec > nd ? prec : nd;\n"
          "    int field = sign + prefix + dlen;\n"
          "    int zeros = dlen - nd;\n"
          "    int spaces = 0;\n"
          "    if (width > field) { if (zero) zeros += width - field; else spaces = width - field; }\n"
          "    char *p = out;\n"
          "    while (spaces-- > 0) *p++ = ' ';\n"
          "    if (sign) *p++ = '-';\n"
          "    if (prefix) { *p++ = '0'; *p++ = upper ? 'X' : 'x'; }\n"
          "    while (zeros-- > 0) *p++ = '0';\n"
          "    while (nd > 0) *p++ = rev[--nd];\n"
          "    return (int)(p - out);\n"
          "}\n"
          "/* Fixed-notation float field (the {:.p} / {:f} forms) without\n"
          " * snprintf: exact integer arithmetic (M x 10^p x 2^shift with\n"
          " * round-half-even on the exact remainder) for |v| < 1e15 and\n"
          " * prec <= 20; glibc snprintf fallback inside for anything else,\n"
          " * so results match the interpreter's %.*f bit-for-bit. */\n"
          "static int ro_fmt_fixed(char *out, int cap, double v, int prec, int width, int zero) {\n"
          "    char corebuf[768];\n"
          "    int neg = signbit(v) != 0;\n"
          "    double av = neg ? -v : v;\n"
          "    const char *core;\n"
          "    int corelen;\n"
          "    if (av < 1e15 && prec <= 20) {\n"
          "        int e = 0;\n"
          "        double fr = frexp(av, &e);\n"
          "        uint64_t M = (uint64_t)ldexpl((long double)fr, 53);\n"
          "        __uint128_t num = M;\n"
          "        for (int i = 0; i < prec; i++) num *= 10;\n"
          "        int s = 53 - e;\n"
          "        __uint128_t q = 0;\n"
          "        if (s < 127) {\n"
          "            q = num >> s;\n"
          "            __uint128_t rem = num - (q << s);\n"
          "            __uint128_t half = (__uint128_t)1 << (s - 1);\n"
          "            if (rem > half || (rem == half && (q & 1))) q++;\n"
          "        }\n"
          "        char rev[48]; int nd = 0;\n"
          "        if (!q) rev[nd++] = '0';\n"
          "        while (q) { rev[nd++] = (char)('0' + (int)(q % 10)); q /= 10; }\n"
          "        char *cp = corebuf;\n"
          "        if (nd <= prec) *cp++ = '0';\n"
          "        else for (int i = nd - 1; i >= prec; i--) *cp++ = rev[i];\n"
          "        if (prec > 0) { *cp++ = '.'; for (int i = prec - 1; i >= 0; i--) *cp++ = i < nd ? rev[i] : '0'; }\n"
          "        core = corebuf; corelen = (int)(cp - corebuf);\n"
          "    } else {\n"
          "        corelen = snprintf(corebuf, sizeof corebuf, \"%.*f\", prec, av);\n"
          "        if (corelen < 0) return -1;\n"
          "        core = corebuf;\n"
          "    }\n"
          "    int field = (neg ? 1 : 0) + corelen;\n"
          "    int spaces = 0, zeros = 0;\n"
          "    if (width > field) { if (zero) zeros = width - field; else spaces = width - field; }\n"
          "    if (field + spaces > cap) return -1;\n"
          "    char *p = out;\n"
          "    while (spaces-- > 0) *p++ = ' ';\n"
          "    if (neg) *p++ = '-';\n"
          "    while (zeros-- > 0) *p++ = '0';\n"
          "    memcpy(p, core, (size_t)corelen); p += corelen;\n"
          "    *p = 0;\n"
          "    return (int)(p - out);\n"
          "}\n"
          "static char *ro_format_default(RoVal v) {\n"
          "    char buf[128];\n"
          "    switch (v.tag) {\n"
          "        case 0: snprintf(buf, sizeof buf, \"%lld\", (long long)v.i); return xstrdup2(buf);\n"
          "        case 6: snprintf(buf, sizeof buf, \"%llu\", (unsigned long long)(uint64_t)v.i); return xstrdup2(buf);\n"
          "        case 1: snprintf(buf, sizeof buf, \"%.15g\", v.f); return xstrdup2(buf);\n"
          "        case 2: return xstrdup2(v.i ? \"true\" : \"false\");\n"
          "        case 3: { char *s = xmalloc(5); unsigned char *p3 = (unsigned char *)s; int64_t cp3 = v.i; if (cp3 < 0 || cp3 > 0x10FFFF || (cp3 >= 0xD800 && cp3 <= 0xDFFF)) cp3 = 0xFFFD; if (cp3 < 0x80) { p3[0] = (unsigned char)cp3; p3[1] = 0; } else if (cp3 < 0x800) { p3[0] = 0xC0 | (cp3 >> 6); p3[1] = 0x80 | (cp3 & 0x3F); p3[2] = 0; } else if (cp3 < 0x10000) { p3[0] = 0xE0 | (cp3 >> 12); p3[1] = 0x80 | ((cp3 >> 6) & 0x3F); p3[2] = 0x80 | (cp3 & 0x3F); p3[3] = 0; } else { p3[0] = 0xF0 | (cp3 >> 18); p3[1] = 0x80 | ((cp3 >> 12) & 0x3F); p3[2] = 0x80 | ((cp3 >> 6) & 0x3F); p3[3] = 0x80 | (cp3 & 0x3F); p3[4] = 0; } return s; }\n"
          "        case 5: { StrBuf sb = {0}; if (v.fmt) v.fmt(&sb, v.ptr); return sb.buf ? sb.buf : xstrdup2(\"\"); }\n"
          "        default: return xstrdup2(v.s ? v.s : \"\");\n"
          "    }\n"
          "}\n"
          "static char *ro_format_with_spec(RoVal v, RoFmtSpec sp, const char *file, int line) {\n"
          "    char buf[256];\n"
          "    if (sp.type == 'x' || sp.type == 'X' || sp.type == 'b' || sp.type == 'o') {\n"
          "        if (v.tag != 0 && v.tag != 3 && v.tag != 6) { char m[128]; snprintf(m, sizeof m, \"{:%c} needs an integer, got %s\", sp.type, v.tn); ro_fmt_die_at(file, line, m); }\n"
          "        int base = sp.type == 'b' ? 2 : sp.type == 'o' ? 8 : 16;\n"
          "        uint64_t mag; int neg = 0;\n"
          "        if (v.tag == 6) mag = (uint64_t)v.i;\n"
          "        else if (v.i < 0) { neg = 1; mag = (uint64_t)(-(v.i + 1)) + 1; }\n"
          "        else mag = (uint64_t)v.i;\n"
          "        StrBuf sb = {0}; ro_fmt_radix(&sb, mag, neg, base, sp.type == 'X', sp.alt);\n"
          "        char *rs = sb.buf ? sb.buf : xstrdup2(\"\");\n"
          "        if (sp.prec >= 0) {\n"
          "            size_t slen = strlen(rs); size_t idx = 0;\n"
          "            if (rs[idx] == '-') idx++;\n"
          "            if (rs[idx] == '0' && (rs[idx+1] == 'x' || rs[idx+1] == 'X' || rs[idx+1] == 'b' || rs[idx+1] == 'o')) idx += 2;\n"
          "            size_t digits = slen - idx;\n"
          "            if ((size_t)sp.prec > digits) {\n"
          "                StrBuf nb = {0}; for (size_t k2 = 0; k2 < idx; k2++) sb_putc(&nb, rs[k2]);\n"
          "                for (size_t k2 = 0; k2 < (size_t)sp.prec - digits; k2++) sb_putc(&nb, '0');\n"
          "                sb_puts(&nb, rs + idx); free(rs); return nb.buf ? nb.buf : xstrdup2(\"\");\n"
          "            }\n"
          "        }\n"
          "        return rs;\n"
          "    }\n"
          "    if (sp.type == 'f' || sp.type == 'e' || sp.type == 'E') {\n"
          "        if (v.tag != 0 && v.tag != 1 && v.tag != 3 && v.tag != 6) { char m[128]; snprintf(m, sizeof m, \"{:%c} needs a number, got %s\", sp.type, v.tn); ro_fmt_die_at(file, line, m); }\n"
          "        double d = v.tag == 1 ? v.f : (v.tag == 6 ? (double)(uint64_t)v.i : (double)v.i);\n"
          "        int prec = sp.prec >= 0 ? sp.prec : 6;\n"
          "        if (sp.type == 'f') snprintf(buf, sizeof buf, \"%.*f\", prec, d);\n"
          "        else snprintf(buf, sizeof buf, sp.type == 'E' ? \"%.*E\" : \"%.*e\", prec, d);\n"
          "        return xstrdup2(buf);\n"
          "    }\n"
          "    if (sp.prec >= 0) {\n"
          "        if (v.tag == 1) { snprintf(buf, sizeof buf, \"%.*f\", sp.prec, v.f); return xstrdup2(buf); }\n"
          "        if (v.tag == 4) { size_t n = 0; int64_t cnt = 0; while (v.s[n] && cnt < sp.prec) { size_t a; ro_utf8_decode(v.s + n, &a); n += a; cnt++; } char *o = xmalloc(n + 1); memcpy(o, v.s, n); o[n] = 0; return o; }\n"
          "        if (v.tag == 0 || v.tag == 3 || v.tag == 6) {\n"
          "            char *base = ro_format_default(v); size_t len = strlen(base);\n"
          "            size_t digits = base[0] == '-' ? len - 1 : len;\n"
          "            if ((size_t)sp.prec > digits) {\n"
          "                StrBuf sb = {0}; size_t zeros = (size_t)sp.prec - digits;\n"
          "                if (base[0] == '-') sb_putc(&sb, '-');\n"
          "                for (size_t k = 0; k < zeros; k++) sb_putc(&sb, '0');\n"
          "                sb_puts(&sb, base[0] == '-' ? base + 1 : base); free(base); return sb.buf;\n"
          "            }\n"
          "            return base;\n"
          "        }\n"
          "    }\n"
          "    return ro_format_default(v);\n"
          "}\n"
          "static void ro_format_into(StrBuf *sb, const char *prefix, const char *file, int line, const char *fmt, int nargs, va_list ap) {\n"
          "    int argi = 0;\n"
          "    if (prefix) sb_puts(sb, prefix);\n"
          "    for (size_t i = 0; fmt[i]; ) {\n"
          "        char c = fmt[i];\n"
          "        if (c == '{' && fmt[i+1] == '{') { sb_putc(sb, '{'); i += 2; continue; }\n"
          "        if (c == '}' && fmt[i+1] == '}') { sb_putc(sb, '}'); i += 2; continue; }\n"
          "        if (c != '{') { sb_putc(sb, c); i++; continue; }\n"
          "        size_t j = i + 1; while (fmt[j] && fmt[j] != '}') j++;\n"
          "        if (!fmt[j]) ro_fmt_die_at(file, line, \"unterminated '{' in format string (use '{{' for a literal brace)\");\n"
          "        RoFmtSpec sp; memset(&sp, 0, sizeof sp); sp.prec = -1;\n"
          "        const char *s = fmt + i + 1; const char *send = fmt + j;\n"
          "        if (s < send && *s == ':') s++;\n"
          "        if (s < send && *s == '#') { sp.alt = 1; s++; }\n"
          "        if (s + 1 < send && *s == '0' && isdigit((unsigned char)s[1])) { sp.zero_pad = 1; s++; }\n"
          "        if (s < send && isdigit((unsigned char)*s)) { sp.width = 0; while (s < send && isdigit((unsigned char)*s)) { sp.width = sp.width * 10 + (*s - '0'); s++; } }\n"
          "        if (s < send && *s == '.') { s++; sp.prec = 0; while (s < send && isdigit((unsigned char)*s)) { sp.prec = sp.prec * 10 + (*s - '0'); s++; } }\n"
          "        if (s < send) {\n"
          "            if (s + 1 == send && strchr(\"xXbofeE\", *s)) sp.type = *s;\n"
          "            else { char m[512]; snprintf(m, sizeof m, \"bad format specifier ':%.*s' (try {}, {:.2}, {:x}, {:#x}, {:05})\", (int)(send - (fmt + i + 1)), fmt + i + 1); ro_fmt_die_at(file, line, m); }\n"
          "        }\n"
          "        if (argi >= nargs) ro_fmt_die_at(file, line, \"format string has more placeholders than arguments\");\n"
          "        RoVal v = va_arg(ap, RoVal); argi++;\n"
          "        char *base = ro_format_with_spec(v, sp, file, line);\n"
          "        int len = (int)strlen(base);\n"
          "        int numeric = sp.type == 'x' || sp.type == 'X' || sp.type == 'b' || sp.type == 'o' || sp.type == 'f' || sp.type == 'e' || sp.type == 'E' || v.tag == 0 || v.tag == 1 || v.tag == 6;\n"
          "        if (sp.width > len) {\n"
          "            int pad = sp.width - len;\n"
          "            if (!numeric) { sb_puts(sb, base); for (int k = 0; k < pad; k++) sb_putc(sb, ' '); }\n"
          "            else if (sp.zero_pad) {\n"
          "                int idx = 0; if (base[idx] == '-') idx++;\n"
          "                if (base[idx] == '0' && (base[idx+1] == 'x' || base[idx+1] == 'X' || base[idx+1] == 'b' || base[idx+1] == 'o')) idx += 2;\n"
          "                for (int k = 0; k < idx; k++) sb_putc(sb, base[k]);\n"
          "                for (int k = 0; k < pad; k++) sb_putc(sb, '0');\n"
          "                sb_puts(sb, base + idx);\n"
          "            } else { for (int k = 0; k < pad; k++) sb_putc(sb, ' '); sb_puts(sb, base); }\n"
          "        } else sb_puts(sb, base);\n"
          "        free(base);\n"
          "        i = j + 1;\n"
          "    }\n"
          "    if (argi < nargs) { char m[128]; snprintf(m, sizeof m, \"%d argument(s) given but the format string has no placeholder for them\", nargs - argi); ro_fmt_die_at(file, line, m); }\n"
          "}\n"
          
          "static void ro_prt_v(FILE *out, int newline, const char *prefix, const char *file, int line, const char *fmt, int nargs, va_list ap) {\n"
          "    StrBuf sb = {0};\n"
          "    ro_format_into(&sb, prefix, file, line, fmt, nargs, ap);\n"
          "    if (sb.buf) fputs(sb.buf, out);\n"
          "    free(sb.buf);\n"
          "    if (newline) fputc('\\n', out);\n"
          "    fflush(out);\n"
          "}\n"
"static void ro_prt(FILE *out, int newline, const char *file, int line, const char *fmt, int nargs, ...) {\n"
          "    va_list ap; va_start(ap, nargs); ro_prt_v(out, newline, NULL, file, line, fmt, nargs, ap); va_end(ap);\n"
          "}\n"
          "static void ro_eprt_impl(FILE *out, int newline, const char *kind, int fatal, const char *file, int line, const char *fmt, int nargs, va_list ap) {\n"
          "    fflush(stdout);\n"
          "    char prefix[64]; snprintf(prefix, sizeof prefix, \"error[%s]: \", kind);\n"
          "    ro_prt_v(out, newline, prefix, file, line, fmt, nargs, ap);\n"
          "    if (fatal) exit(ro_err_code(kind));\n"
          "}\n"
                    "static char *ro_sprint(const char *file, int line, const char *fmt, int nargs, ...) {\n"
          "    StrBuf sb = {0};\n"
          "    va_list ap; va_start(ap, nargs);\n"
          "    ro_format_into(&sb, NULL, file, line, fmt, nargs, ap);\n"
          "    va_end(ap);\n"
          "    return ro_str_box_take(sb.buf ? sb.buf : xstrdup2(\"\"));\n"
          "}\n",
          g_em->out);
    /* Per-kind eprt wrappers. */
    for (size_t i = 0; i < sizeof(ERROR_KINDS) / sizeof(ERROR_KINDS[0]); i++) {
        fprintf(g_em->out,
            "static void ro_eprt_%s(FILE *out, int newline, const char *file, int line, const char *fmt, int nargs, ...) {\n"
            "    va_list ap; va_start(ap, nargs); ro_eprt_impl(out, newline, \"%s\", 0, file, line, fmt, nargs, ap); va_end(ap);\n"
            "}\n"
            "static void ro_eprt_%s_fatal(FILE *out, int newline, const char *file, int line, const char *fmt, int nargs, ...) {\n"
            "    va_list ap; va_start(ap, nargs); ro_eprt_impl(out, newline, \"%s\", 1, file, line, fmt, nargs, ap); va_end(ap);\n"
            "}\n",
            ERROR_KINDS[i].name, ERROR_KINDS[i].name,
            ERROR_KINDS[i].name, ERROR_KINDS[i].name);
    }
    /* Defer machinery. */
    fputs("typedef struct RoDefer { void (*fn)(void *); void *ctx; struct RoDefer *next; } RoDefer;\n"
          "static void ro_defer_push(RoDefer **list, void (*fn)(void *), void *ctx) {\n"
          "    RoDefer *d = xmalloc(sizeof *d); d->fn = fn; d->ctx = ctx; d->next = *list; *list = d;\n"
          "}\n"
          "static void ro_run_defers(RoDefer **list) {\n"
          "    while (*list) { RoDefer *d = *list; *list = d->next; d->fn(d->ctx); free(d->ctx); free(d); }\n"
          "}\n", g_em->out);
    g_em->out = prev;
}

/* io builtin definitions (into the io stream; needs Res structs). */
static void em_io_definitions(void) {
    FILE *prev = em_switch(g_em->f_io);
    fputs("static char *readln(void) {\n"
          "    fflush(stdout);\n"
          "    char *buf = NULL; size_t cap = 0; ssize_t n = getline(&buf, &cap, stdin);\n"
          "    if (n < 0) { free(buf); return ro_str_box(\"\"); }\n"
          "    while (n > 0 && (buf[n-1] == '\\n' || buf[n-1] == '\\r')) buf[--n] = 0;\n"
          "    return ro_str_box_take(buf);\n"
          "}\n"
          "static int file_exists(const char *path) { struct stat st; return stat(path, &st) == 0; }\n", g_em->out);
    /* read_file -> Res_string */
    fputs("static struct Res_string read_file(const char *path) {\n"
          "    FILE *f = fopen(path, \"rb\");\n"
          "    if (!f) { char *m = xmalloc(strlen(path) + 40); sprintf(m, \"could not read file '%s'\", path); return (struct Res_string){ .ok = 0, .kind = \"file\", .message = ro_str_box_take(m), .val = 0 }; }\n"
          "    long sz = -1;\n"
          "    if (fseek(f, 0, SEEK_END) == 0) { sz = ftell(f); if (sz < 0 || fseek(f, 0, SEEK_SET) != 0) sz = -1; }\n"
          "    if (sz >= 0) {\n"
          "        RoStrHdr *h = xmalloc(sizeof(RoStrHdr) + (size_t)sz + 1);\n"
          "        h->refcount = 1; h->len = 0;\n"
          "        size_t cap = (size_t)sz + 1, len = 0; h->cap = (int64_t)cap - 1; h->cplen = -1;\n"
          "        for (;;) {\n"
          "            if (len == cap) { cap *= 2; h = xrealloc(h, sizeof(RoStrHdr) + cap); h->cap = (int64_t)cap - 1; }\n"
          "            size_t got = fread(h->data + len, 1, cap - len, f);\n"
          "            if (got == 0) break;\n"
          "            len += got;\n"
          "        }\n"
          "        int bad2 = ferror(f); fclose(f);\n"
          "        if (bad2) { char *m = xmalloc(strlen(path) + 40); sprintf(m, \"could not read file '%s'\", path); free(h); return (struct Res_string){ .ok = 0, .kind = \"file\", .message = ro_str_box_take(m), .val = 0 }; }\n"
          "        h->len = (int64_t)len; h->data[len] = 0;\n"
          "        return (struct Res_string){ .ok = 1, .kind = \"unknown\", .message = NULL, .val = h->data };\n"
          "    }\n"
          "    StrBuf sb = {0}; char chunk[65536]; size_t n;\n"
          "    while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) sb_putn(&sb, chunk, n);\n"
          "    int bad = ferror(f); fclose(f);\n"
          "    if (bad) { char *m = xmalloc(strlen(path) + 40); sprintf(m, \"could not read file '%s'\", path); free(sb.buf); return (struct Res_string){ .ok = 0, .kind = \"file\", .message = ro_str_box_take(m), .val = 0 }; }\n"
          "    if (!sb.buf) sb_puts(&sb, \"\");\n"
          "    return (struct Res_string){ .ok = 1, .kind = \"unknown\", .message = NULL, .val = ro_str_box_take(sb.buf) };\n"
          "}\n", g_em->out);
    fputs("static struct Res_void write_file(const char *path, const char *content) {\n"
          "    FILE *f = fopen(path, \"wb\");\n"
          "    if (!f) { char *m = xmalloc(strlen(path) + 40); sprintf(m, \"could not write file '%s'\", path); return (struct Res_void){ .ok = 0, .kind = \"file\", .message = ro_str_box_take(m), .val = 0 }; }\n"
          "    size_t len = strlen(content);\n"
          "    int bad = (fwrite(content, 1, len, f) != len);\n"
          "    if (fclose(f) == EOF) bad = 1;\n"
          "    if (bad) { char *m = xmalloc(strlen(path) + 40); sprintf(m, \"could not write file '%s'\", path); return (struct Res_void){ .ok = 0, .kind = \"file\", .message = ro_str_box_take(m), .val = 0 }; }\n"
          "    return (struct Res_void){ .ok = 1, .kind = \"unknown\", .message = NULL, .val = 0 };\n"
          "}\n", g_em->out);
    fputs("static struct Res_i64 parse_i64(const char *s) {\n"
          "    /* Fast path: [+-]?digits -- strtoll's locale/space handling is\n"
          "       * the slow path; anything else falls through to it unchanged. */\n"
          "    { const unsigned char *p = (const unsigned char *)s; int neg = 0;\n"
          "      if (*p == '-' || *p == '+') { neg = (*p == '-'); p++; }\n"
          "      if (*p >= '0' && *p <= '9') { uint64_t uv = 0; int ovf = 0; const unsigned char *q = p;\n"
          "        while (*q >= '0' && *q <= '9') { uint64_t d = (uint64_t)(*q - '0'); if (uv > (UINT64_MAX - d) / 10) ovf = 1; else uv = uv * 10 + d; q++; }\n"
          "        if (*q == '\\0' && !ovf) { uint64_t lim = neg ? (uint64_t)INT64_MAX + 1 : (uint64_t)INT64_MAX;\n"
          "          if (uv <= lim) { int64_t val = neg ? (uv == (uint64_t)INT64_MAX + 1 ? INT64_MIN : -(int64_t)uv) : (int64_t)uv;\n"
          "            return (struct Res_i64){ .ok = 1, .kind = \"unknown\", .message = NULL, .val = val }; } }\n"
          "      }\n"
          "    }\n"
          "    errno = 0; char *end = NULL; long long v = strtoll(s, &end, 10);\n"
          "    if (end == s || *end != 0 || errno == ERANGE) { char *m = xmalloc(strlen(s) + 40); sprintf(m, \"could not parse '%s' as i64\", s); return (struct Res_i64){ .ok = 0, .kind = \"parse\", .message = ro_str_box_take(m), .val = 0 }; }\n"
          "    return (struct Res_i64){ .ok = 1, .kind = \"unknown\", .message = NULL, .val = (int64_t)v };\n"
          "}\n"
          "static struct Res_f64 parse_f64(const char *s) {\n"
          "    char *end = NULL; double v = strtod(s, &end);\n"
          "    if (end == s || *end != 0) { char *m = xmalloc(strlen(s) + 40); sprintf(m, \"could not parse '%s' as f64\", s); return (struct Res_f64){ .ok = 0, .kind = \"parse\", .message = ro_str_box_take(m), .val = 0 }; }\n"
          "    return (struct Res_f64){ .ok = 1, .kind = \"unknown\", .message = NULL, .val = v };\n"
          "}\n", g_em->out);
    g_em->out = prev;
}

/* ------------------------------------------------------------------ */
/* Driver: rolang_emit_c                                               */
/* ------------------------------------------------------------------ */

/* Stream buffers: open_memstream where available (glibc); a tmpfile
 * backed fallback keeps the build working on platforms without it
 * (macOS/BSD), per SPEC §12 portability. */
#if defined(EM_FORCE_TMPFILE) || defined(_WIN32) || defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__)
typedef struct EmMemMap {
    FILE *f;
    char **buf;
    size_t *sz;
    struct EmMemMap *next;
} EmMemMap;
static EmMemMap *g_em_mem_maps;

static FILE *em_open(char **buf, size_t *sz) {
    FILE *f = tmpfile();
    if (!f) fail_at(1, "internal error: tmpfile failed");
    EmMemMap *m = xmalloc(sizeof *m);
    m->f = f; m->buf = buf; m->sz = sz;
    m->next = g_em_mem_maps;
    g_em_mem_maps = m;
    *buf = NULL;
    *sz = 0;
    return f;
}

static void em_close_stream(FILE *f) {
    for (EmMemMap **pp = &g_em_mem_maps; *pp; pp = &(*pp)->next) {
        if ((*pp)->f == f) {
            EmMemMap *m = *pp;
            *pp = m->next;
            fflush(f);
            long end = ftell(f);
            size_t n = end > 0 ? (size_t)end : 0;
            char *b = xmalloc(n + 1);
            rewind(f);
            if (n && fread(b, 1, n, f) != n) { /* short read: zero-fill */ memset(b, 0, n + 1); }
            b[n] = '\0';
            *m->buf = b;
            *m->sz = n;
            free(m);
            fclose(f);
            return;
        }
    }
    fclose(f);
}
#else
static FILE *em_open(char **buf, size_t *sz) {
    FILE *f = open_memstream(buf, sz);
    if (!f) fail_at(1, "internal error: open_memstream failed");
    return f;
}

static void em_close_stream(FILE *f) { fclose(f); }
#endif

int rolang_emit_c(void *prog_void, FILE *out) {
    Program *prog = prog_void;
    Emitter em;
    memset(&em, 0, sizeof em);
    em.prog = prog;
    g_em = &em;
    em.f_prelude = em_open(&em.b_prelude, &em.n_prelude);
    em.f_types = em_open(&em.b_types, &em.n_types);
    em.f_fmt = em_open(&em.b_fmt, &em.n_fmt);
    em.f_globdecl = em_open(&em.b_globdecl, &em.n_globdecl);
    em.f_io = em_open(&em.b_io, &em.n_io);
    em.f_proto = em_open(&em.b_proto, &em.n_proto);
    em.f_body = em_open(&em.b_body, &em.n_body);
    em.f_thunks = em_open(&em.b_thunks, &em.n_thunks);
    em.f_globinit = em_open(&em.b_globinit, &em.n_globinit);
    em.f_main = em_open(&em.b_main, &em.n_main);
    em.out = em.f_prelude;

    /* Forward declarations for class structs (pointer fields) and
     * their release/formatter functions, so self-referential classes
     * (class Node { next: [Node]; }) can be emitted in any order. */
    em.out = em.f_types;
    for (int i = 0; i < prog->class_count; i++) {
        if (classdef_is_template(&prog->classes[i])) continue;
        fprintf(em.out, "struct %s;\n", em_class_cname(prog->classes[i].name));
        fprintf(em.out, "static void ro_release_Class_%s(struct %s *o);\n",
                em_type_suffix(prog->classes[i].name), em_class_cname(prog->classes[i].name));
        fprintf(em.out, "static void ro_fmt_Class_%s(StrBuf *sb, const struct %s *o);\n",
                em_type_suffix(prog->classes[i].name), em_class_cname(prog->classes[i].name));
    }
    /* Enum release prototypes (Result release functions may call them
     * before the enum's own emission runs). */
    for (int i = 0; i < prog->enum_count; i++) {
        if (prog->enums[i].type_param_count > 0) continue;
        fprintf(em.out, "struct %s;\n", em_enum_cname(prog->enums[i].name));
        fprintf(em.out, "static void ro_release_Enum_%s(struct %s *o);\n",
                em_type_suffix(prog->enums[i].name), em_enum_cname(prog->enums[i].name));
    }
    fputc('\n', em.out);

    /* Globals: collect types/order, emit declarations. */
    em_collect_globals(prog);
    em.out = em.f_globdecl;
    for (int i = 0; i < g_globdecl_count; i++) {
        if (g_globdecls[i].gen_origin)
            fprintf(em.out, "static struct GenCl_%s * v_%s;\n",
                    g_globdecls[i].gen_origin, g_globdecls[i].name);
        else
            fprintf(em.out, "static %s v_%s;\n", em_ctype(g_globdecls[i].type), g_globdecls[i].name);
    }

    /* Prelude (runtime). */
    if (prog->imported_flipper) em_emit_struct_for("[string]");
    em_prelude();

    /* io types + definitions. */
    if (prog->imported_io) {
        em_emit_struct_for("Result[string,file]");
        em_emit_struct_for("Result[void,file]");
        em_emit_struct_for("Result[i64,parse]");
        em_emit_struct_for("Result[f64,parse]");
        em_io_definitions();
    }

    /* Prototypes (user functions + constructors + dispatchers). */
    em.out = em.f_proto;
    for (int i = 0; i < prog->func_count; i++) em_prototype(&prog->funcs[i]);
    for (int i = 0; i < prog->class_count; i++) em_ctor_prototype(&prog->classes[i]);
    em_dispatchers();
    /* super-dispatcher prototypes */
    for (int ci = 0; ci < prog->class_count; ci++) {
        ClassDef *cd = &prog->classes[ci];
        if (!cd->parent_name) continue;
        int dup_parent = 0;
        for (int pj = 0; pj < ci; pj++)
            if (prog->classes[pj].parent_name &&
                strcmp(prog->classes[pj].parent_name, cd->parent_name) == 0) dup_parent = 1;
        if (dup_parent) continue;
        em_super_protos_for_parent(cd->parent_name);
    }

    /* Bodies. (Lambda definitions are deferred: captures are only
     * known once every creation site has been emitted.) */
    em.out = em.f_body;
    for (int i = 0; i < prog->func_count; i++)
        if (!em_is_lambda_name(prog->funcs[i].name)) em_function(&prog->funcs[i]);
    for (int i = 0; i < prog->class_count; i++) em_ctor_definition(&prog->classes[i]);
    for (int i = 0; i < prog->class_count; i++)
        em_dispatcher_defs_for_declared(prog->classes[i].name, 0);
    em_super_dispatchers();
    em_generic_dispatchers();
    em_generic_invokers();
    for (int i = 0; i < prog->iface_count; i++)
        em_dispatcher_defs_for_declared(prog->ifaces[i].name, 1);

    /* Globals init (env holds only globals now). */
    em.out = em.f_globinit;
    em_globals_init(prog);

    /* Lambda definitions (drain: nested lambdas register more). */
    em.out = em.f_body;
    for (int li = 0; li < g_em_lambda_count; li++) {
        FuncDef *lf = find_function(g_em_lambdas[li].name);
        if (!lf) continue;
        g_em_cur_lambda_idx = li;
        em_function(lf);
        g_em_cur_lambda_idx = -1;
    }

    /* Job entry definitions (concurrency launches). */
    em.out = em.f_body;
    em_flush_job_entries();

    /* C main driver. */
    em.out = em.f_main;
    {
        FuncDef *main_fn = find_function("main");
        if (main_fn && g_main_instantiate && main_fn->type_param_count > 0) {
            FuncDef *cl = instantiate_func_with_args(main_fn, g_main_type_args,
                                                     g_main_type_arg_count);
            if (cl) main_fn = cl;
        }
        const char *mret = (main_fn && main_fn->ret_type) ? main_fn->ret_type : "void";
        char *mcname = NULL;
        {
            char *suf = em_type_suffix(main_fn ? main_fn->name : "main");
            mcname = xmalloc(strlen(suf) + 8);
            sprintf(mcname, "ro_fn_%s", suf);
            free(suf);
        }
        fputs("int main(int argc, char **argv) {\n    ro_argc = argc; ro_argv = argv;\n    ro_globals_init();\n", em.out);
        if (!main_fn) {
            fputs("    return 0;\n", em.out);
        } else if (strcmp(mret, "void") == 0) {
            fprintf(em.out, "    %s();\n    return 0;\n", mcname);
        } else if (em_is_result_type(mret)) {
            char *vt = NULL, *ek = NULL;
            result_type_parts(mret, &vt, &ek);
            fprintf(em.out, "    struct %s __mr = %s();\n", em_result_struct_name(mret), mcname);
            fputs("    if (!__mr.ok) { fprintf(stderr, \"error[%s]: %s\\n\", __mr.kind ? __mr.kind : \"unknown\", __mr.message ? __mr.message : \"error\"); return ro_err_code(__mr.kind ? __mr.kind : \"unknown\"); }\n", em.out);
            if (vt && (strcmp(vt, "i64") == 0 || strcmp(vt, "char") == 0))
                fputs("    return (int)(__mr.val & 0xFF);\n", em.out);
            else if (vt && strcmp(vt, "f64") == 0)
                fputs("    return (int)((int64_t)__mr.val & 0xFF);\n", em.out);
            else
                fputs("    return 0;\n", em.out);
        } else if (strcmp(mret, "f64") == 0) {
            fprintf(em.out, "    double __mr = %s();\n    return (int)((int64_t)__mr & 0xFF);\n", mcname, em.out);
        } else {
            fprintf(em.out, "    %s __mr = %s();\n    return (int)(__mr & 0xFF);\n", em_ctype(mret), mcname, em.out);
        }
        free(mcname);
        fputs("}\n", em.out);
    }

    /* Flush + assemble in dependency order. */
    em_close_stream(em.f_prelude); em_close_stream(em.f_types); em_close_stream(em.f_fmt);
    em_close_stream(em.f_globdecl); em_close_stream(em.f_io); em_close_stream(em.f_proto);
    em_close_stream(em.f_body); em_close_stream(em.f_thunks); em_close_stream(em.f_globinit);
    em_close_stream(em.f_main);
    FILE *streams[] = { NULL };
    (void)streams;
    fwrite(em.b_prelude, 1, em.n_prelude, out);
    fwrite(em.b_types, 1, em.n_types, out);
    fwrite(em.b_fmt, 1, em.n_fmt, out);
    fwrite(em.b_globdecl, 1, em.n_globdecl, out);
    fwrite(em.b_io, 1, em.n_io, out);
    fwrite(em.b_proto, 1, em.n_proto, out);
    fwrite(em.b_body, 1, em.n_body, out);
    fwrite(em.b_thunks, 1, em.n_thunks, out);
    fwrite(em.b_globinit, 1, em.n_globinit, out);
    fwrite(em.b_main, 1, em.n_main, out);
    return 0;
}
