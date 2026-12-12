/* script.h - the werkkzeug4 animation script language - single-header C99 library (stb style)

   A port of wz4lib/script.cpp (ScriptContext, ScriptCompiler, ScriptExecute, ScriptSpline) and of the scanner it uses (util/scanner.cpp),
   not a new language. The scripts of the production are small ("Rot.y = time*0.2;"), but the compiler is ported whole so that what a script
   means does not depend on which of its features the 40 scripts of the document happen to use. They are the regression suite; the original
   itself (tools/oracle) is the oracle, both for those scripts and for synthetic ones that reach every operator and type rule.

   MODEL (the original's)
     * A node binds the parameters it lets scripts animate as symbols for the duration of one execution: a symbol is a lower-cased name,
       a value is a typed array of 32-bit words (int, float, colour) that lives in the caller's memory: the script reads and writes the
       node's parameter words in place. `time`, `basetime`, `localtime` are globals; a Spline op binds its spline under its name.
     * The source is compiled on first execution, against the types the symbols have at that moment (that is how `rot.y` gets a type), into
       32-bit codes: command | type<<8 | count<<16, operands following. A compile error is reported and retried on the next execution; a
       runtime error discards the code (so it is recompiled next time).
     * Types: int, float, colour (one 32-bit ARGB word), each with a count (arrays and vectors); string is a keyword but not implemented.
     * Semantics worth knowing: names are case-insensitive; `x.xyz`/`x[2..3]` select elements; `a ~ f(b)` calls f with a as first argument;
       int/int is integer division; float comparisons are compiled with the INTEGER opcodes (the original's mode 0x0200 overwrites the
       type), so they compare bit patterns: right for non-negative values only. This is reproduced, not fixed.

   DELIBERATE DIFFERENCES (everything else is the original)
     * Untrusted input: the code buffer, the value stack, the nesting depth and the instruction count are bounded and checked; integer division
       by zero and out-of-range array indices are script errors (the original traps or reads out of bounds). Shift counts are taken modulo 32.
     * string values, `print` (the string % operator) and char literals are rejected at compile time ("not supported").
     * ScriptSpline: Eval (all modes, bounds) is ported; EvalD and ArcLength (editor tools) are not.
     * float->int conversions follow x86 (an out-of-range value gives INT_MIN) instead of being undefined.
     * Pointers in the code stream are symbol indices.

   USAGE
     In exactly one translation unit:   #define SCRIPT_IMPLEMENTATION  +  #define GFXMATH_IMPLEMENTATION (or link gfxmath's)
                                        #include <cube/core/script.h>

     script_ctx *ctx = script_ctx_new();
     script_symbol *rot = script_symbol_add(ctx, "rot");           // once, at node creation
     script_code *code = script_code_new("Rot.y = time*0.2;");      // once per node
     // per execution:
     script_begin(ctx);
     script_bind_global(ctx, script_symbol_add(ctx,"time"), script_make(ctx, SCRIPT_FLOAT, 1) ...);   // see script_make_float_global
     script_bind_local(ctx, rot, SCRIPT_FLOAT, 3, words);            // the node's parameter words
     if (!script_code_execute(code, ctx)) puts(code->error);
     script_flush_local(ctx);
     script_end(ctx);

   CONFIGURATION: SCRIPT_STATIC (static API), SCRIPT_MALLOC/SCRIPT_FREE.
*/
#ifndef SCRIPT_H_INCLUDED
#define SCRIPT_H_INCLUDED

#include <cube/core/gfxmath.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef SCRIPT_API
#ifdef SCRIPT_STATIC
#define SCRIPT_API static
#else
#define SCRIPT_API extern
#endif
#endif

typedef enum script_type { SCRIPT_INT = 1, SCRIPT_FLOAT = 2, SCRIPT_STRING = 3, SCRIPT_COLOR = 4 } script_type;

#define SCRIPT_ERROR_MAX 256
#define SCRIPT_CODE_MAX  0x10000 /* words of compiled code (the original's buffer) */
#define SCRIPT_STACK_MAX 0x10000 /* values on the execution stack */
#define SCRIPT_STEPS_MAX 0x10000 /* instructions per execution: "endless loop" beyond */
#define SCRIPT_DEPTH_MAX 200     /* nesting of expressions and statements */

/* ---- splines (ScriptSpline) ---- */
enum { SCRIPT_SPLINE_STEP = 0, SCRIPT_SPLINE_LINEAR, SCRIPT_SPLINE_UNIFORM_HERMITE, SCRIPT_SPLINE_HERMITE, SCRIPT_SPLINE_UNIFORM_BSPLINE };
enum { SCRIPT_BOUND_MASK = 3, SCRIPT_BOUND_CLAMP = 0, SCRIPT_BOUND_WRAP = 1, SCRIPT_BOUND_ZERO = 2, SCRIPT_BOUND_EXTRAPOLATE = 3 };

typedef struct script_key {
  float time, value;
} script_key;
typedef struct script_curve {
  script_key *keys;
  int count;
} script_curve;

typedef struct script_spline {
  int count; /* channels */
  int mode, flags, bindings;
  float max_time;
  uint32_t rot_clamp_mask; /* channels that are angles in 0..1 */
  script_curve *curves;
} script_spline;

/* A spline as the Spline op of the document describes it (RNSpline::Init): `dimensions`+1 channels; the array holds entries of 4 words
   { time (float), use (int, the channel), value (float), select (int) }, n_entries of them, row after row. NULL on out of memory/bad input. */
SCRIPT_API script_spline *script_spline_from_op(int dimensions, int mode, int flags, float max_time, int grab_cam_mode, const uint32_t *array,
                                                uint32_t n_entries);
/* A one-channel spline over keys that are already in time order and used as they are (RNBeat::Init); bindings 0. NULL on out of memory/bad input. */
SCRIPT_API script_spline *script_spline_from_keys(int mode, int flags, float max_time, const script_key *keys, int n);
SCRIPT_API void script_spline_free(script_spline *s);
SCRIPT_API void script_spline_eval(const script_spline *s, float time, float *result, int count); /* count <= s->count */

/* ---- symbols, values, context ---- */
typedef struct script_symbol script_symbol;
typedef struct script_value script_value;
typedef struct script_ctx script_ctx;

SCRIPT_API script_ctx *script_ctx_new(void);
SCRIPT_API void script_ctx_free(script_ctx *c);
SCRIPT_API script_symbol *script_symbol_add(script_ctx *c, const char *name); /* lower-cased; the same name gives the same symbol */

/* One execution: begin, bind, run codes, flush, end. begin binds the built-in functions; end unbinds everything. */
SCRIPT_API void script_begin(script_ctx *c);
SCRIPT_API void script_end(script_ctx *c);
SCRIPT_API void script_push_global(script_ctx *c);
SCRIPT_API void script_pop_global(script_ctx *c);
SCRIPT_API void script_flush_local(script_ctx *c);
/* ScriptContext::ProtectGlobal: every variable bound in any scope (functions and splines excepted) is bound again, as a copy, in the current scope, so
   that what a node writes to a global is undone when its scope is popped. 0 when out of memory (the context is left as it was). */
SCRIPT_API int script_protect_global(script_ctx *c);
/* ScriptSymbol access, as Wz4RenderContext::GetTime/SetTime do it: only a float variable of one element counts. 0 when the symbol has no such value. */
SCRIPT_API int script_symbol_get_float(const script_symbol *sym, float *out);
SCRIPT_API int script_symbol_set_float(script_symbol *sym, float value);
/* the spline a symbol is bound to (a value that is a spline), or NULL */
SCRIPT_API const script_spline *script_symbol_spline(const script_symbol *sym);

/* Values live until script_end. The words are the caller's memory (bound by reference) or storage of the context (made). */
SCRIPT_API script_value *script_make_value(script_ctx *c, script_type type, int count);                  /* zeroed storage owned by the context */
SCRIPT_API script_value *script_make_bound(script_ctx *c, script_type type, int count, uint32_t *words); /* the caller's words */
SCRIPT_API script_value *script_make_spline_value(script_ctx *c, const script_spline *s);
SCRIPT_API uint32_t *script_value_words(script_value *v);
SCRIPT_API void script_bind_global(script_ctx *c, script_symbol *sym, script_value *v);
SCRIPT_API void script_bind_local(script_ctx *c, script_symbol *sym, script_value *v); /* flushed by script_flush_local */
/* convenience: make + bind */
SCRIPT_API void script_bind_local_words(script_ctx *c, script_symbol *sym, script_type type, int count, uint32_t *words);

/* ---- code ---- */
typedef struct script_code {
  char *source;
  uint32_t *code;
  uint32_t code_words;
  char error[SCRIPT_ERROR_MAX];
} script_code;

SCRIPT_API script_code *script_code_new(const char *source);
SCRIPT_API void script_code_free(script_code *s);
/* 1 on success; 0 and s->error otherwise. Sources of nothing but white space succeed without doing anything. */
SCRIPT_API int script_code_execute(script_code *s, script_ctx *c);

#ifdef __cplusplus
}
#endif
#endif /* SCRIPT_H_INCLUDED */

#ifdef SCRIPT_IMPLEMENTATION
#ifndef SCRIPT_IMPLEMENTATION_DONE
#define SCRIPT_IMPLEMENTATION_DONE

#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef SCRIPT_MALLOC
#define SCRIPT_MALLOC(n) malloc(n)
#define SCRIPT_FREE(p)   free(p)
#endif

#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#elif defined(__GNUC__)
#pragma GCC push_options
#pragma GCC optimize("fp-contract=off")
#endif

/* ---- the codes (ScriptCodeEnum): the numbers matter only inside this file ---- */
enum {
  SC_INT = SCRIPT_INT << 8,
  SC_FLOAT = SCRIPT_FLOAT << 8,
  SC_STRING = SCRIPT_STRING << 8,
  SC_COLOR = SCRIPT_COLOR << 8,

  SC_ADD = 1,
  SC_SUB,
  SC_MUL,
  SC_DIV,
  SC_MOD,
  SC_DOT,
  SC_NEG,
  SC_FTOI,
  SC_ITOF,
  SC_SHIFTL,
  SC_SHIFTR,
  SC_ROLL,
  SC_ROLR,
  SC_NOT,
  SC_NOTNOT,
  SC_LOGAND,
  SC_LOGOR,
  SC_BINAND,
  SC_BINOR,
  SC_BINXOR,
  SC_EQ,
  SC_NE,
  SC_GT,
  SC_GE,
  SC_LT,
  SC_LE,
  SC_B,
  SC_BT,
  SC_BF,
  SC_STOP,
  SC_LITERAL,
  SC_GETVAR,
  SC_SETVAR,
  SC_CLEARVAR,
  SC_GETVARR,
  SC_SETVARR,
  SC_CLEARVARR,
  SC_MAKELOCAL,
  SC_MAKEGLOBAL,
  SC_IMPORT,
  SC_IMPORTDEFAULT,
  SC_SPLINE,
  SC_CAT,
  SC_INDEX,
  SC_SPLICE,
  SC_DUP,
  SC_CALL,
  SC_COND,
  SC_TILDE,
  SC_ASSIGN,
  SC_ABS,
  SC_SIGN,
  SC_MAX,
  SC_MIN,
  SC_SIN,
  SC_COS,
  SC_SIN1,
  SC_COS1,
  SC_TAN,
  SC_ATAN,
  SC_ATAN2,
  SC_SQRT,
  SC_POW,
  SC_EXP,
  SC_LOG,
  SC_SMOOTHSTEP,
  SC_RAMPUP,
  SC_RAMPDOWN,
  SC_TRIANGLE,
  SC_PULSE,
  SC_EXPEASE,
  SC_FADEINOUT,
  SC_NOISE,
  SC_PERLINNOISE,
  SC_CLAMP,
  SC_LENGTH,
  SC_NORMALIZE,
  SC_MAP,
  SC_PRINT,
  SC_CTOF,
  SC_FTOC,

  STAT_BLOCK = 1,
  STAT_LOCAL,
  STAT_GLOBAL,
  STAT_IMPORT,
  STAT_ASSIGN,
  STAT_IF,
  STAT_DO,
  STAT_WHILE,

  TOK_END = 0,
  TOK_ERROR,
  TOK_INTV,
  TOK_FLOATV,
  TOK_NAME,
  TOK_STRINGV,
  TOK_CHARV,
  TOK_ELLIPSES = 22,
  TOK_INT = 0x100,
  TOK_FLOAT,
  TOK_STRING,
  TOK_COLOR,
  TOK_ENUM,
  TOK_STRUCT,
  TOK_UNION,
  TOK_CLASS,
  TOK_TYPE,
  TOK_FUNC,
  TOK_ATTRIBUTE,
  TOK_CAST,
  TOK_IF,
  TOK_ELSE,
  TOK_SWITCH,
  TOK_CASE,
  TOK_WHILE,
  TOK_DO,
  TOK_BREAK,
  TOK_CONTINUE,
  TOK_GLOBAL,
  TOK_IMPORT,
  TOK_PI,
  TOK_PI2,
  TOK_ROLR,
  TOK_ROLL,
  TOK_INC,
  TOK_DEC,
  TOK_SHIFTR,
  TOK_SHIFTL,
  TOK_EQ,
  TOK_NE,
  TOK_LE,
  TOK_GE,
  TOK_TILDETILDE,
  TOK_LOGAND,
  TOK_LOGOR
};

/* ---- the context ---- */

struct script_symbol {
  char name[256];
  script_value *value;
  int ctype, ccount; /* compiler type information (0 == nothing bound) */
};

typedef struct script_func {
  char name[16];
  int result_type, result_var, result_count; /* ScriptFuncArg: Type, VarCount (index of a variable count), Count */
  int arg_type[4], arg_var[4], arg_count[4];
  int n_args;
  int primitive;
} script_func;

struct script_value {
  int type, count;
  script_symbol *symbol;
  script_value *scope_link, *old_value;
  const script_func *func;
  const script_spline *spline;
  uint32_t *words;
};

typedef struct script_chunk {
  struct script_chunk *next;
  size_t used, size;
} script_chunk;

struct script_ctx {
  script_symbol **symbols;
  int n_symbols, cap_symbols;
  script_value **scopes;
  int n_scopes, cap_scopes;
  script_value *locals;
  script_func funcs[32];
  int n_funcs;
  script_chunk *pool;
  uint32_t *stack;
  gm_perlin perlin;
  int perlin_ready;
  char error[SCRIPT_ERROR_MAX];
};

static void *script__pool_alloc(script_ctx *c, size_t n)
{
  n = (n + 15) & ~(size_t)15;
  script_chunk *ch = c->pool;
  if (!ch || ch->size - ch->used < n) {
    const size_t size = n > 0x4000 ? n : 0x4000;
    ch = (script_chunk *)SCRIPT_MALLOC(sizeof *ch + size);
    if (!ch) return NULL;
    ch->next = c->pool;
    ch->used = 0;
    ch->size = size;
    c->pool = ch;
  }
  void *p = (char *)(ch + 1) + ch->used;
  ch->used += n;
  memset(p, 0, n);
  return p;
}

static void script__pool_reset(script_ctx *c)
{
  while (c->pool) {
    script_chunk *next = c->pool->next;
    SCRIPT_FREE(c->pool);
    c->pool = next;
  }
}

/* one prototype element: i|f, then '#n' (a variable count, shared by all elements with the same n) or a fixed count; an optional ',' follows */
static const char *script__scan_arg(const char *s, int *type, int *var, int *count)
{
  int index = 0, n = 1;
  if (*s == 'i')
    *type = 1;
  else if (*s == 'f')
    *type = 2;
  else
    return NULL;
  s++;
  if (*s == '#') {
    index = 1;
    s++;
  }
  if (*s >= '0' && *s <= '9') {
    n = 0;
    while (*s >= '0' && *s <= '9') n = n * 10 + (*s++ - '0');
  }
  if (*s == ',') s++;
  *var = index ? n : 0;
  *count = index ? 0 : n;
  return s;
}

/* "f#1:f#1,f,f" is float#1 func(float#1, float, float) */
static void script__add_func(script_ctx *c, const char *name, const char *proto, int primitive)
{
  script_func *f = &c->funcs[c->n_funcs++];
  memset(f, 0, sizeof *f);
  snprintf(f->name, sizeof f->name, "%s", name);
  f->primitive = primitive;
  const char *s = script__scan_arg(proto, &f->result_type, &f->result_var, &f->result_count);
  if (s && *s == ':') {
    s++;
    while (f->n_args < 4 && (s = script__scan_arg(s, &f->arg_type[f->n_args], &f->arg_var[f->n_args], &f->arg_count[f->n_args])) != NULL) f->n_args++;
  }
}

SCRIPT_API script_ctx *script_ctx_new(void)
{
  script_ctx *c = (script_ctx *)SCRIPT_MALLOC(sizeof *c);
  if (!c) return NULL;
  memset(c, 0, sizeof *c);
  c->stack = (uint32_t *)SCRIPT_MALLOC(sizeof(uint32_t) * SCRIPT_STACK_MAX);
  if (!c->stack) {
    SCRIPT_FREE(c);
    return NULL;
  }
  static const struct {
    const char *name, *proto;
    int prim;
  } builtins[] = {
    { "abs", "f:f", SC_ABS },
    { "sign", "f:f", SC_SIGN },
    { "max", "f:ff", SC_MAX },
    { "min", "f:ff", SC_MIN },
    { "sin", "f:f", SC_SIN },
    { "cos", "f:f", SC_COS },
    { "sin1", "f:f", SC_SIN1 },
    { "cos1", "f:f", SC_COS1 },
    { "tan", "f:f", SC_TAN },
    { "atan", "f:f", SC_ATAN },
    { "atan2", "f:ff", SC_ATAN2 },
    { "sqrt", "f:f", SC_SQRT },
    { "pow", "f:ff", SC_POW },
    { "exp", "f:f", SC_EXP },
    { "log", "f:f", SC_LOG },
    { "smoothstep", "f:f", SC_SMOOTHSTEP },
    { "fadeinout", "f:ffff", SC_FADEINOUT },
    { "rampup", "f:f", SC_RAMPUP },
    { "rampdown", "f:f", SC_RAMPDOWN },
    { "triangle", "f:f", SC_TRIANGLE },
    { "pulse", "f:ff", SC_PULSE },
    { "expease", "f:ff", SC_EXPEASE },
    { "noise", "f:f", SC_NOISE },
    { "perlinnoise", "f:ff", SC_PERLINNOISE },
    { "clamp", "f#1:f#1,f,f", SC_CLAMP },
    { "length", "f:f#1", SC_LENGTH },
    { "dot", "f:f#1,f#1", SC_DOT },
    { "normalize", "f#1:f#1", SC_NORMALIZE },
    { "map", "f#1:f#1,f,f", SC_MAP },
  };
  for (size_t i = 0; i < sizeof builtins / sizeof builtins[0]; i++) script__add_func(c, builtins[i].name, builtins[i].proto, builtins[i].prim);
  return c;
}

SCRIPT_API void script_ctx_free(script_ctx *c)
{
  if (!c) return;
  for (int i = 0; i < c->n_symbols; i++) SCRIPT_FREE(c->symbols[i]);
  SCRIPT_FREE(c->symbols);
  SCRIPT_FREE(c->scopes);
  script__pool_reset(c);
  SCRIPT_FREE(c->stack);
  SCRIPT_FREE(c);
}

SCRIPT_API script_symbol *script_symbol_add(script_ctx *c, const char *name)
{
  char lower[256];
  size_t n = 0;
  for (; name[n] && n < sizeof lower - 1; n++) lower[n] = (char)((name[n] >= 'A' && name[n] <= 'Z') ? name[n] + 32 : name[n]);
  lower[n] = 0;
  for (int i = 0; i < c->n_symbols; i++)
    if (!strcmp(c->symbols[i]->name, lower)) return c->symbols[i];
  if (c->n_symbols == c->cap_symbols) {
    const int cap = c->cap_symbols ? c->cap_symbols * 2 : 64;
    script_symbol **s = (script_symbol **)SCRIPT_MALLOC(sizeof(script_symbol *) * (size_t)cap);
    if (!s) return NULL;
    if (c->n_symbols) memcpy(s, c->symbols, sizeof(script_symbol *) * (size_t)c->n_symbols);
    SCRIPT_FREE(c->symbols);
    c->symbols = s;
    c->cap_symbols = cap;
  }
  script_symbol *sym = (script_symbol *)SCRIPT_MALLOC(sizeof *sym);
  if (!sym) return NULL;
  memset(sym, 0, sizeof *sym);
  memcpy(sym->name, lower, n + 1);
  c->symbols[c->n_symbols++] = sym;
  return sym;
}

SCRIPT_API script_value *script_make_value(script_ctx *c, script_type type, int count)
{
  script_value *v = (script_value *)script__pool_alloc(c, sizeof *v);
  if (!v) return NULL;
  v->type = (int)type;
  v->count = count < 0 ? -count : count;
  const int dim = count == 0 ? 1 : count;
  if (dim > 0) {
    v->words = (uint32_t *)script__pool_alloc(c, sizeof(uint32_t) * (size_t)dim);
    if (!v->words) return NULL;
  }
  return v;
}

SCRIPT_API script_value *script_make_bound(script_ctx *c, script_type type, int count, uint32_t *words)
{
  script_value *v = (script_value *)script__pool_alloc(c, sizeof *v);
  if (!v) return NULL;
  v->type = (int)type;
  v->count = count;
  v->words = words;
  return v;
}

SCRIPT_API script_value *script_make_spline_value(script_ctx *c, const script_spline *s)
{
  script_value *v = (script_value *)script__pool_alloc(c, sizeof *v);
  if (!v) return NULL;
  v->type = SCRIPT_FLOAT;
  v->count = s->count;
  v->spline = s;
  return v;
}

SCRIPT_API uint32_t *script_value_words(script_value *v) { return v->words; }

SCRIPT_API void script_bind_local(script_ctx *c, script_symbol *sym, script_value *val)
{
  if (!sym || !val) return;
  val->old_value = sym->value;
  val->symbol = sym;
  sym->value = val;
  val->scope_link = c->locals;
  c->locals = val;
}

SCRIPT_API void script_bind_global(script_ctx *c, script_symbol *sym, script_value *val)
{
  if (!sym || !val || c->n_scopes == 0) return;
  val->old_value = sym->value;
  val->symbol = sym;
  sym->value = val;
  val->scope_link = c->scopes[c->n_scopes - 1];
  c->scopes[c->n_scopes - 1] = val;
}

SCRIPT_API void script_bind_local_words(script_ctx *c, script_symbol *sym, script_type type, int count, uint32_t *words)
{ script_bind_local(c, sym, script_make_bound(c, type, count, words)); }

static void script__unlink(script_value *sv)
{
  while (sv) {
    script_value *next = sv->scope_link;
    if (sv->symbol) sv->symbol->value = sv->old_value;
    sv->old_value = NULL;
    sv->symbol = NULL;
    sv->scope_link = NULL;
    sv = next;
  }
}

SCRIPT_API void script_push_global(script_ctx *c)
{
  if (c->n_scopes == c->cap_scopes) {
    const int cap = c->cap_scopes ? c->cap_scopes * 2 : 8;
    script_value **s = (script_value **)SCRIPT_MALLOC(sizeof(script_value *) * (size_t)cap);
    if (!s) return;
    if (c->n_scopes) memcpy(s, c->scopes, sizeof(script_value *) * (size_t)c->n_scopes);
    SCRIPT_FREE(c->scopes);
    c->scopes = s;
    c->cap_scopes = cap;
  }
  c->scopes[c->n_scopes++] = NULL;
}

SCRIPT_API void script_pop_global(script_ctx *c)
{
  if (c->n_scopes == 0) return;
  script_value *sv = c->scopes[--c->n_scopes];
  script__unlink(sv);
}

SCRIPT_API void script_flush_local(script_ctx *c)
{
  script__unlink(c->locals);
  c->locals = NULL;
}

SCRIPT_API int script_protect_global(script_ctx *c)
{
  int n = 0;
  for (int s = 0; s < c->n_scopes; s++)
    for (script_value *v = c->scopes[s]; v; v = v->scope_link)
      if (!v->func && !v->spline && v->symbol && v->symbol->value == v) n++;
  if (n == 0) return 1;
  script_value **list = (script_value **)SCRIPT_MALLOC(sizeof(script_value *) * (size_t)n);
  if (!list) return 0;
  int k = 0;
  for (int s = 0; s < c->n_scopes; s++)
    for (script_value *v = c->scopes[s]; v; v = v->scope_link)
      if (!v->func && !v->spline && v->symbol && v->symbol->value == v) list[k++] = v;
  int ok = 1;
  for (int i = 0; i < k; i++) {
    script_value *copy = script_make_value(c, (script_type)list[i]->type, list[i]->count);
    if (!copy) {
      ok = 0;
      break;
    }
    const int dim = list[i]->count == 0 ? 1 : list[i]->count;
    if (list[i]->words) memcpy(copy->words, list[i]->words, sizeof(uint32_t) * (size_t)dim);
    script_bind_global(c, list[i]->symbol, copy);
  }
  SCRIPT_FREE(list);
  return ok;
}

SCRIPT_API int script_symbol_get_float(const script_symbol *sym, float *out)
{
  if (!sym || !sym->value || sym->value->type != SCRIPT_FLOAT || sym->value->count != 1 || !sym->value->words) return 0;
  memcpy(out, sym->value->words, sizeof(float));
  return 1;
}

SCRIPT_API const script_spline *script_symbol_spline(const script_symbol *sym) { return sym && sym->value ? sym->value->spline : NULL; }

SCRIPT_API int script_symbol_set_float(script_symbol *sym, float value)
{
  if (!sym || !sym->value || sym->value->type != SCRIPT_FLOAT || sym->value->count != 1 || !sym->value->words) return 0;
  memcpy(sym->value->words, &value, sizeof(float));
  return 1;
}

SCRIPT_API void script_begin(script_ctx *c)
{
  script__pool_reset(c);
  script_push_global(c);
  for (int i = 0; i < c->n_funcs; i++) {
    script_symbol *sym = script_symbol_add(c, c->funcs[i].name);
    script_value *v = (script_value *)script__pool_alloc(c, sizeof *v);
    if (!v || !sym) return;
    v->type = c->funcs[i].result_type;
    v->count = c->funcs[i].result_count;
    v->func = &c->funcs[i];
    script_bind_global(c, sym, v);
  }
}

SCRIPT_API void script_end(script_ctx *c)
{
  while (c->n_scopes > 0) script_pop_global(c);
  script_flush_local(c);
  script__pool_reset(c);
}

/* ---- splines ---- */

static int script__key_cmp(const void *a, const void *b)
{
  const script_key *x = (const script_key *)a, *y = (const script_key *)b;
  return x->time < y->time ? -1 : x->time > y->time;
}

SCRIPT_API void script_spline_free(script_spline *s)
{
  if (!s) return;
  for (int i = 0; i < s->count; i++) SCRIPT_FREE(s->curves[i].keys);
  SCRIPT_FREE(s->curves);
  SCRIPT_FREE(s);
}

SCRIPT_API script_spline *script_spline_from_keys(int mode, int flags, float max_time, const script_key *keys, int n)
{
  if (n < 0 || (n && !keys)) return NULL;
  script_spline *s = (script_spline *)SCRIPT_MALLOC(sizeof *s);
  if (!s) return NULL;
  memset(s, 0, sizeof *s);
  s->curves = (script_curve *)SCRIPT_MALLOC(sizeof(script_curve));
  if (!s->curves) {
    SCRIPT_FREE(s);
    return NULL;
  }
  memset(s->curves, 0, sizeof(script_curve));
  s->count = 1;
  s->mode = mode;
  s->flags = flags;
  s->max_time = max_time;
  s->curves[0].keys = (script_key *)SCRIPT_MALLOC(sizeof(script_key) * (size_t)(n ? n : 1));
  if (!s->curves[0].keys) {
    script_spline_free(s);
    return NULL;
  }
  if (n) memcpy(s->curves[0].keys, keys, sizeof(script_key) * (size_t)n);
  s->curves[0].count = n;
  return s;
}

SCRIPT_API script_spline *script_spline_from_op(int dimensions, int mode, int flags, float max_time, int grab_cam_mode, const uint32_t *array,
                                                uint32_t n_entries)
{
  if (dimensions < 0 || dimensions > 7 || (n_entries && !array)) return NULL;
  const int count = dimensions + 1;
  script_spline *s = (script_spline *)SCRIPT_MALLOC(sizeof *s);
  if (!s) return NULL;
  memset(s, 0, sizeof *s);
  s->curves = (script_curve *)SCRIPT_MALLOC(sizeof(script_curve) * (size_t)count);
  if (!s->curves) {
    SCRIPT_FREE(s);
    return NULL;
  }
  memset(s->curves, 0, sizeof(script_curve) * (size_t)count);
  s->count = count;
  s->mode = mode;
  s->flags = flags;
  s->max_time = max_time;
  s->bindings = grab_cam_mode;
  if (grab_cam_mode == 1) s->rot_clamp_mask = 0x07;
  if (grab_cam_mode == 2) s->rot_clamp_mask = 0x38;

  uint32_t sum[8] = { 0 };
  for (uint32_t i = 0; i < n_entries; i++) {
    const int32_t use = (int32_t)array[i * 4 + 1];
    if (use >= 0 && use < count) sum[use]++;
  }
  for (int i = 0; i < count; i++) {
    s->curves[i].keys = (script_key *)SCRIPT_MALLOC(sizeof(script_key) * (sum[i] + 4));
    if (!s->curves[i].keys) {
      script_spline_free(s);
      return NULL;
    }
  }
  for (uint32_t i = 0; i < n_entries; i++) {
    const int32_t use = (int32_t)array[i * 4 + 1];
    if (use < 0 || use >= count) continue;
    script_curve *cv = &s->curves[use];
    union {
      uint32_t u;
      float f;
    } t, v;
    t.u = array[i * 4 + 0];
    v.u = array[i * 4 + 2];
    cv->keys[cv->count].time = t.f;
    cv->keys[cv->count].value = v.f;
    cv->count++;
  }
  for (int i = 0; i < count; i++) { /* the original's exchange sort (sSortUp): not stable for equal times, and the order it leaves them in is what evaluates */
    script_key *k = s->curves[i].keys;
    const int n = s->curves[i].count;
    for (int a = 0; a + 1 < n; a++)
      for (int b = a + 1; b < n; b++)
        if (k[a].time > k[b].time) {
          const script_key t = k[a];
          k[a] = k[b];
          k[b] = t;
        }
  }
  (void)script__key_cmp;
  if ((flags & SCRIPT_BOUND_MASK) == SCRIPT_BOUND_WRAP) { /* a looping spline gets two keys of the other end on each side */
    for (int i = 0; i < count; i++) {
      script_curve *cv = &s->curves[i];
      const int max = cv->count;
      if (max >= 2) {
        script_key k0 = cv->keys[0], k1 = cv->keys[1], k2 = cv->keys[max - 2], k3 = cv->keys[max - 1];
        k0.time += max_time;
        k1.time += max_time;
        k2.time -= max_time;
        k3.time -= max_time;
        memmove(cv->keys + 2, cv->keys, sizeof(script_key) * (size_t)max);
        cv->keys[0] = k2;
        cv->keys[1] = k3;
        cv->keys[max + 2] = k0;
        cv->keys[max + 3] = k1;
        cv->count = max + 4;
      }
    }
  }
  return s;
}

SCRIPT_API void script_spline_eval(const script_spline *s, float time, float *result, int count)
{
  if (count > s->count) count = s->count;
  switch (s->flags & SCRIPT_BOUND_MASK) {
  case SCRIPT_BOUND_CLAMP: time = gm_clampf(time, 0.0f, s->max_time); break;
  case SCRIPT_BOUND_WRAP: time = gm_absmodf(time, s->max_time); break;
  case SCRIPT_BOUND_ZERO:
    if (time <= 0 || time >= s->max_time) {
      for (int i = 0; i < count; i++) result[i] = 0;
      return;
    }
    break;
  default: break;
  }
  for (int i = 0; i < count; i++) {
    const script_key *curve = s->curves[i].keys;
    const int max = s->curves[i].count;
    script_key k0, k1, k2, k3;
    float c0 = 0, c1 = 0, c2 = 0, c3 = 0, t, t0, t1, t2;
    int n, found = 0;
    for (n = 0; n < max - 1; n++)
      if (time >= curve[n].time && time < curve[n + 1].time) {
        found = 1;
        break;
      }
    if (!found) {
      if (max == 0) {
        result[i] = 0;
      } else if (max == 1) {
        result[i] = curve[0].value;
      } else if (time <= curve[0].time) {
        const float v0 = curve[0].value, tt0 = curve[0].time, v1 = curve[1].value, tt1 = curve[1].time;
        result[i] = v0 - (v1 - v0) * (tt0 - time) / (tt1 - tt0);
      } else {
        const float v0 = curve[max - 2].value, tt0 = curve[max - 2].time, v1 = curve[max - 1].value, tt1 = curve[max - 1].time;
        result[i] = v1 + (v1 - v0) * (time - tt1) / (tt1 - tt0);
      }
      continue;
    }
    k1 = curve[n];
    k2 = curve[n + 1];
    if (n - 1 < 0) {
      k0.time = k1.time * 2 - k2.time;
      k0.value = k1.value * 2 - k2.value;
    } else
      k0 = curve[n - 1];
    if (n + 2 >= max) {
      k3.time = k2.time * 2 - k1.time;
      k3.value = k2.value * 2 - k1.value;
    } else
      k3 = curve[n + 2];
    t1 = k2.time - k1.time;
    t = (time - k1.time) / t1;
    switch (s->mode) {
    case SCRIPT_SPLINE_STEP:
      c0 = 0;
      c1 = 1;
      c2 = 0;
      c3 = 0;
      break;
    case SCRIPT_SPLINE_LINEAR:
      c0 = 0;
      c1 = 1 - t;
      c2 = t;
      c3 = 0;
      break;
    case SCRIPT_SPLINE_UNIFORM_HERMITE:
      t0 = k1.time - k0.time;
      t2 = k3.time - k2.time;
      gm_hermite_uniform(t, t0, t1, t2, &c0, &c1, &c2, &c3);
      break;
    case SCRIPT_SPLINE_UNIFORM_BSPLINE: gm_bspline_uniform(t, &c0, &c1, &c2, &c3); break;
    case SCRIPT_SPLINE_HERMITE: gm_hermite(t, &c0, &c1, &c2, &c3); break;
    default: break;
    }
    if ((1u << i) & s->rot_clamp_mask) {
      float v[4];
      v[0] = gm_modf(k0.value, 1);
      v[1] = gm_modf(k1.value, 1);
      v[2] = gm_modf(k2.value, 1);
      v[3] = gm_modf(k3.value, 1);
      for (int g = 0; g < 8 && v[1] > v[0] + 0.5f; g++) v[1] -= 1; /* bounded: the original loops until it fits, a NaN or huge value never does */
      for (int g = 0; g < 8 && v[1] < v[0] - 0.5f; g++) v[1] += 1;
      for (int g = 0; g < 8 && v[2] > v[1] + 0.5f; g++) v[2] -= 1;
      for (int g = 0; g < 8 && v[2] < v[1] - 0.5f; g++) v[2] += 1;
      for (int g = 0; g < 8 && v[3] > v[2] + 0.5f; g++) v[3] -= 1;
      for (int g = 0; g < 8 && v[3] < v[2] - 0.5f; g++) v[3] += 1;
      result[i] = gm_modf(c0 * v[0] + c1 * v[1] + c2 * v[2] + c3 * v[3], 1);
    } else {
      result[i] = c0 * k0.value + c1 * k1.value + c2 * k2.value + c3 * k3.value;
    }
  }
}

/* ---- the compiler (ScriptCompiler and the scanner of util/scanner.cpp) ---- */

typedef struct sc_expr {
  int kind, type, count, range0, range1;
  struct sc_expr *a, *b, *c, *d;
  union {
    uint32_t *literal;
    script_symbol *symbol;
  } u;
} sc_expr;

typedef struct sc_stat {
  int kind;
  struct sc_stat *next, *child, *alt;
  sc_expr *expr;
} sc_stat;

typedef struct sc_comp {
  script_ctx *ctx;
  const char *s; /* the scan pointer */
  int line, newline, begin_of_file;
  int token;
  int32_t val_i;
  float val_f;
  char name[256];
  int errors;
  char errmsg[SCRIPT_ERROR_MAX];
  script_chunk *pool;
  uint32_t *code;
  int index;
  int depth;
  jmp_buf fatal;
} sc_comp;

static void sc__error(sc_comp *C, const char *fmt, ...)
{
  if (C->errors == 0) {
    int n = snprintf(C->errmsg, sizeof C->errmsg, "line %d: ", C->line);
    va_list ap;
    va_start(ap, fmt);
    if (n > 0 && (size_t)n < sizeof C->errmsg) n += vsnprintf(C->errmsg + n, sizeof C->errmsg - (size_t)n, fmt, ap);
    va_end(ap);
    if (n > 0 && (size_t)n < sizeof C->errmsg - 1) {
      C->errmsg[n] = '\n';
      C->errmsg[n + 1] = 0;
    }
  }
  C->errors++;
}

/* a failure that cannot be recovered from: out of memory, nesting too deep, code too large */
static void sc__fatal(sc_comp *C, const char *what)
{
  sc__error(C, "%s", what);
  longjmp(C->fatal, 1);
}

static void *sc__alloc(sc_comp *C, size_t n)
{
  n = (n + 15) & ~(size_t)15;
  script_chunk *ch = C->pool;
  if (!ch || ch->size - ch->used < n) {
    const size_t size = n > 0x4000 ? n : 0x4000;
    ch = (script_chunk *)SCRIPT_MALLOC(sizeof *ch + size);
    if (!ch) sc__fatal(C, "out of memory");
    ch->next = C->pool;
    ch->used = 0;
    ch->size = size;
    C->pool = ch;
  }
  void *p = (char *)(ch + 1) + ch->used;
  ch->used += n;
  memset(p, 0, n);
  return p;
}

/* ---- scanner ---- */

static int sc__is_letter(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
static int sc__is_digit(int c) { return c >= '0' && c <= '9'; }

static void sc__scan(sc_comp *C)
{
  const char *s;
  C->token = TOK_ERROR;
  C->val_i = 0;
  C->val_f = 0;
  C->newline = 0;
  for (;;) { /* morespace: */
    s = C->s;
    while (*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t') {
      if (*s == '\n') {
        C->line++;
        C->newline = 1;
      }
      s++;
    }
    if (*s == 0) {
      C->token = TOK_END;
      C->s = s;
      return;
    }
    if (s[0] == '/' && s[1] == '*') {
      s += 2;
      while (s[0] && !(s[0] == '*' && s[1] == '/')) {
        if (*s == '\n') C->line++;
        s++;
      }
      if (*s == 0) {
        sc__error(C, "eol reached in /* */ comment");
        C->s = s;
        return;
      }
      s += 2;
      C->s = s;
      continue;
    }
    if (s[0] == '/' && s[1] == '/') {
      s += 2;
      while (*s != 0 && *s != '\n' && *s != '\r') s++;
      C->newline = 1;
      C->s = s;
      continue;
    }
    if ((C->newline || C->begin_of_file) && *s == '#') { /* #line N "file" and #error; any other # line is a comment (below) */
      if (!strncmp(s, "#line ", 6)) {
        s += 6;
        while (*s == ' ') s++;
        if (sc__is_digit(*s)) {
          int32_t line = 0;
          while (sc__is_digit(*s)) line = (int32_t)((uint32_t)line * 10u + (uint32_t)(*s++ - '0'));
          C->line = line;
          while (*s == ' ') s++;
          if (*s == '"') {
            s++;
            int i = 0;
            while (s[i] != '"' && s[i] != 0 && i < 255) i++;
            s += i;
            if (*s == '"') {
              s++;
              while (*s == ' ') s++;
              if (*s == '\n' || *s == 0) {
                C->s = s;
                continue;
              }
            }
          }
        }
        sc__error(C, "error in #line directive");
        C->s = s;
        return;
      }
      if (!strncmp(s, "#error ", 7)) {
        sc__error(C, "#error directive");
        C->s = s;
        return;
      }
    }
    if (*s == '#') { /* sSF_NUMBERCOMMENT: a full-line comment */
      s += 1;
      while (*s != 0 && *s != '\n' && *s != '\r') s++;
      C->newline = 1;
      C->s = s;
      continue;
    }
    break;
  }
  C->begin_of_file = 0;

  /* tokens, longest first */
  {
    static const struct {
      const char *text;
      int token;
    } three[] = { { ">>>", TOK_ROLR }, { "<<<", TOK_ROLL } };
    static const struct {
      const char *text;
      int token;
    } two[] = { { "++", TOK_INC },    { "--", TOK_DEC },    { "..", TOK_ELLIPSES }, { "&&", TOK_LOGAND }, { "||", TOK_LOGOR }, { "~~", TOK_TILDETILDE },
                { ">>", TOK_SHIFTR }, { "<<", TOK_SHIFTL }, { "==", TOK_EQ },       { "!=", TOK_NE },     { "<=", TOK_LE },    { ">=", TOK_GE } };
    for (size_t i = 0; i < sizeof three / sizeof three[0]; i++)
      if (!strncmp(s, three[i].text, 3)) {
        C->token = three[i].token;
        C->s = s + 3;
        return;
      }
    for (size_t i = 0; i < sizeof two / sizeof two[0]; i++)
      if (!strncmp(s, two[i].text, 2)) {
        C->token = two[i].token;
        C->s = s + 2;
        return;
      }
    if (s[0] == (char)0xc2 && (s[1] == (char)0xba || s[1] == (char)0xb0)) { /* U+00BA and U+00B0 in UTF-8 */
      C->token = (unsigned char)s[1];
      C->s = s + 2;
      return;
    }
    if (*s && strchr("+-*/%^~,.;:!?=<>()[]{}&|", *s)) {
      C->token = (unsigned char)*s;
      C->s = s + 1;
      return;
    }
  }
  if (*s == '"') { /* strings are scanned (to get past them) and refused by the parser */
    s++;
    while (*s != '"' && *s) {
      if (*s == '\n') C->line++;
      if (*s == '\\' && s[1]) s++;
      s++;
    }
    if (*s == '"') {
      C->token = TOK_STRINGV;
      s++;
    }
    C->s = s;
    return;
  }
  if (*s == '\'') {
    s++;
    if (*s == '\\') {
      s++;
      switch (*s) {
      case 'n': C->val_i = '\n'; break;
      case 'r': C->val_i = '\r'; break;
      case 'f': C->val_i = '\f'; break;
      case 't': C->val_i = '\t'; break;
      case '"': C->val_i = '"'; break;
      case '\\': C->val_i = '\\'; break;
      case '0': C->val_i = 0; break;
      case 0: C->s = s; return;
      default: C->val_i = (unsigned char)*s;
      }
      s++;
    } else if (*s != 0) {
      C->val_i = (unsigned char)*s;
      s++;
    } else {
      C->s = s;
      return;
    }
    if (*s != '\'') {
      C->s = s;
      return;
    }
    s++;
    C->token = TOK_CHARV;
    C->s = s;
    return;
  }
  if (sc__is_letter((unsigned char)*s)) {
    int i = 0;
    while (sc__is_letter((unsigned char)*s) || sc__is_digit((unsigned char)*s)) {
      if (i < (int)sizeof C->name - 1)
        C->name[i++] = *s;
      else
        sc__error(C, "name too long");
      s++;
    }
    C->name[i] = 0;
    C->token = TOK_NAME;
    static const struct {
      const char *text;
      int token;
    } keywords[] = { { "int", TOK_INT },
                     { "float", TOK_FLOAT },
                     { "string", TOK_STRING },
                     { "color", TOK_COLOR },
                     { "enum", TOK_ENUM },
                     { "struct", TOK_STRUCT },
                     { "union", TOK_UNION },
                     { "class", TOK_CLASS },
                     { "type", TOK_TYPE },
                     { "func", TOK_FUNC },
                     { "attribute", TOK_ATTRIBUTE },
                     { "cast", TOK_CAST },
                     { "if", TOK_IF },
                     { "else", TOK_ELSE },
                     { "switch", TOK_SWITCH },
                     { "case", TOK_CASE },
                     { "while", TOK_WHILE },
                     { "do", TOK_DO },
                     { "break", TOK_BREAK },
                     { "continue", TOK_CONTINUE },
                     { "global", TOK_GLOBAL },
                     { "import", TOK_IMPORT },
                     { "pi2", TOK_PI2 },
                     { "pi", TOK_PI } };
    for (size_t k = 0; k < sizeof keywords / sizeof keywords[0]; k++)
      if (!strcmp(C->name, keywords[k].text)) {
        C->token = keywords[k].token;
        break;
      }
    C->s = s;
    return;
  }
  if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
    s += 2;
    uint32_t v = 0;
    while ((*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'f') || (*s >= 'A' && *s <= 'F')) {
      v *= 16u;
      if (*s <= '9')
        v += (uint32_t)(*s & 15);
      else
        v += 10u + (uint32_t)((*s - 'a') & 15);
      s++;
    }
    C->val_i = (int32_t)v;
    C->token = TOK_INTV;
    C->s = s;
    return;
  }
  if (s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) {
    s += 2;
    uint32_t v = 0;
    while (*s >= '0' && *s <= '1') {
      v = v * 2u + (uint32_t)(*s & 1);
      s++;
    }
    C->val_i = (int32_t)v;
    C->token = TOK_INTV;
    C->s = s;
    return;
  }
  if (*s >= '0' && *s <= '9') {
    uint32_t vi = 0;
    float vf = 0;
    C->token = TOK_INTV;
    while (*s >= '0' && *s <= '9') {
      vi = vi * 10u + (uint32_t)(*s - '0');
      vf = vf * 10 + (float)(*s - '0');
      s++;
    }
    if (s[0] == '.' && ((s[1] >= '0' && s[1] <= '9') || s[1] == '#')) {
      C->token = TOK_FLOATV;
      s++;
      double dec = 1.0f;
      if (*s == '#') { /* float infinity: 1.#INF */
        s++;
        if (s[0] == 'I' && s[1] == 'N' && s[2] == 'F') {
          s += 3;
          while (*s >= '0' && *s <= '9') s++;
          const uint32_t inf = 0x7f800000u;
          memcpy(&vf, &inf, 4);
        } else {
          C->token = TOK_ERROR;
        }
      } else {
        while (*s >= '0' && *s <= '9') {
          dec = dec / 10;
          vf += (float)(dec * (*s - '0'));
          s++;
        }
      }
    }
    if (*s == 'e') {
      C->token = TOK_FLOATV;
      s++;
      int32_t exp = 0, sign = 1;
      if (*s == '-') {
        sign = -1;
        s++;
      } else if (*s == '+') {
        s++;
      }
      while (*s >= '0' && *s <= '9') {
        exp = (int32_t)((uint32_t)exp * 10u + (uint32_t)(*s - '0'));
        s++;
      }
      exp *= sign;
      vf *= gm_powf(10.0f, (float)exp);
    }
    C->val_i = (int32_t)vi;
    C->val_f = vf;
    C->s = s;
    if (C->token == TOK_ERROR) {
      sc__error(C, "illegal character in input");
      C->s++;
    }
    return;
  }
  sc__error(C, "illegal character in input");
  C->s = s + 1;
}

static int sc__if_token(sc_comp *C, int tok)
{
  if (C->token == tok) {
    sc__scan(C);
    return 1;
  }
  return 0;
}

static void sc__match(sc_comp *C, int tok)
{
  if (tok == C->token) {
    sc__scan(C);
    return;
  }
  if (tok > 0x20 && tok < 0x100)
    sc__error(C, "syntax error: `%c' expected", tok);
  else
    sc__error(C, "syntax error: token %d expected", tok);
}

static void sc__scan_name(sc_comp *C, char *out)
{
  if (C->token == TOK_NAME) {
    memcpy(out, C->name, sizeof C->name);
  } else {
    out[0] = 0;
    sc__error(C, "name expected");
  }
  sc__scan(C);
}

static int32_t sc__scan_int(sc_comp *C)
{
  int32_t sign = 1, r;
  if (sc__if_token(C, '-')) sign = -1;
  if (C->token == TOK_INTV || C->token == TOK_CHARV) {
    r = C->val_i;
    sc__scan(C);
  } else {
    r = 0;
    sc__error(C, "integer expected");
  }
  return (int32_t)((uint32_t)r * (uint32_t)sign);
}

static float sc__scan_float(sc_comp *C)
{
  float sign = 1, r;
  if (sc__if_token(C, '-')) sign = -1;
  if (C->token == TOK_INTV) {
    r = (float)C->val_i;
    sc__scan(C);
  } else if (C->token == TOK_FLOATV) {
    r = C->val_f;
    sc__scan(C);
  } else {
    r = 0;
    sc__error(C, "float expected");
  }
  return r * sign;
}

/* the first character after the current token's lookahead, skipping white space and comments (sScanner::DirtyPeek) */
static int sc__dirty_peek(sc_comp *C)
{
  const char *s = C->s;
  for (;;) {
    while (*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t') s++;
    if (*s == 0) return 0;
    if (s[0] == '/' && s[1] == '*') {
      s += 2;
      while (*s && !(s[0] == '*' && s[1] == '/')) s++;
      if (*s == 0) return 0;
      s += 2;
      continue;
    }
    if ((s[0] == '/' && s[1] == '/') || *s == '#') {
      if (*s == '/')
        s += 2;
      else
        s++;
      while (*s != 0 && *s != '\n' && *s != '\r') s++;
      continue;
    }
    return (unsigned char)*s;
  }
}

/* ---- expressions ---- */

static sc_stat *sc__new_stat(sc_comp *C, int kind)
{
  sc_stat *st = (sc_stat *)sc__alloc(C, sizeof *st);
  st->kind = kind;
  return st;
}

static sc_expr *sc__new_expr(sc_comp *C, int kind, sc_expr *a, sc_expr *b, sc_expr *c, int lit)
{
  sc_expr *e = (sc_expr *)sc__alloc(C, sizeof *e);
  e->kind = kind;
  e->a = a;
  e->b = b;
  e->c = c;
  if (lit > 0) e->u.literal = (uint32_t *)sc__alloc(C, sizeof(uint32_t) * (size_t)lit);
  return e;
}

static void sc__promote_type(sc_comp *C, sc_expr **p)
{
  sc_expr *e = sc__new_expr(C, SC_ITOF, *p, NULL, NULL, 0);
  e->type = SCRIPT_FLOAT;
  e->count = e->a->count;
  *p = e;
}

static void sc__promote_count(sc_comp *C, sc_expr **p, int count)
{
  sc_expr *e = sc__new_expr(C, SC_DUP, *p, NULL, NULL, 0);
  e->type = (*p)->type;
  e->count = count;
  *p = e;
}

static sc_expr *sc__new_expr_ct(sc_comp *C, int kind, sc_expr *a, sc_expr *b, sc_expr *c, int lit)
{
  sc_expr *e = sc__new_expr(C, kind, a, b, c, lit);
  if (e->a) {
    if (e->a->type == 0) sc__error(C, "no type");
    if (e->b) {
      if (e->a->type == SCRIPT_COLOR && e->a->count == 1) {
        e->a = sc__new_expr(C, SC_CTOF, e->a, NULL, NULL, 0);
        e->a->type = SCRIPT_FLOAT;
        e->a->count = 4;
      }
      if (e->b->type == SCRIPT_COLOR && e->b->count == 1) {
        e->b = sc__new_expr(C, SC_CTOF, e->b, NULL, NULL, 0);
        e->b->type = SCRIPT_FLOAT;
        e->b->count = 4;
      }
      if (e->a->type != e->b->type) {
        if (e->a->type == SCRIPT_INT && e->b->type == SCRIPT_FLOAT)
          sc__promote_type(C, &e->a);
        else if (e->b->type == SCRIPT_INT && e->a->type == SCRIPT_FLOAT)
          sc__promote_type(C, &e->b);
        else
          sc__error(C, "type mismatch");
      }
      if (e->a->count != e->b->count) {
        if (e->a->count == 1 && e->b->count > 1)
          sc__promote_count(C, &e->a, e->b->count);
        else if (e->b->count == 1 && e->a->count > 1)
          sc__promote_count(C, &e->b, e->a->count);
        else
          sc__error(C, "count mismatch");
      }
    }
    e->type = e->a->type;
    e->count = e->a->count;
  }
  return e;
}

static void sc__enter(sc_comp *C)
{
  if (++C->depth > SCRIPT_DEPTH_MAX) sc__fatal(C, "nested too deep");
}
static void sc__leave(sc_comp *C) { C->depth--; }

static sc_expr *sc__expr(sc_comp *C);
static sc_expr *sc__expr_r(sc_comp *C, int level);
static sc_expr *sc__value(sc_comp *C);

static void sc__range(sc_comp *C, int *r0, int *r1, sc_expr **ei)
{
  *r0 = *r1 = 0;
  *ei = NULL;
  if (sc__if_token(C, '[')) {
    if (C->token == TOK_INTV) {
      *r0 = sc__scan_int(C);
      if (sc__if_token(C, TOK_ELLIPSES))
        *r1 = sc__scan_int(C) + 1;
      else
        *r1 = *r0 + 1;
      if (*r0 < 0 || *r1 <= *r0 || *r1 > 255) sc__error(C, "range out of bounds"); /* the original builds a negative or huge count here */
    } else {
      *ei = sc__expr(C);
    }
    sc__match(C, ']');
  } else if (sc__if_token(C, '.')) {
    char swizzle[256];
    sc__scan_name(C, swizzle);
    int n[4] = { 0, 0, 0, 0 }, c = 0;
    for (const char *s = swizzle; *s; s++) {
      if (c == 4) sc__error(C, "swizzle mask too long");
      if (C->errors) break;
      switch (*s) {
      case 'x':
      case 'r': n[c++] = 0; break;
      case 'y':
      case 'g': n[c++] = 1; break;
      case 'z':
      case 'b': n[c++] = 2; break;
      case 'w':
      case 'a': n[c++] = 3; break;
      default: sc__error(C, "swizzle mask may only contain .xyzw or .rgba");
      }
    }
    if (C->errors) return;
    if (c < 1) {
      sc__error(C, "empty swizzle");
      return;
    }
    *r0 = n[0];
    *r1 = *r0 + c;
    for (int i = 1; i < c; i++)
      if (n[0] + i != n[i]) sc__error(C, "can't swizzle. 'xyzw' or 'rgba' must be in that exact order!");
  } else {
    sc__error(C, "expected [x], [x..x] or .xyz");
  }
}

static void sc__check_func(sc_comp *C, sc_expr *e, const script_func *func)
{
  int argcount = 0;
  sc_expr *ae[4] = { NULL, NULL, NULL, NULL };
  if (e->a) ae[argcount++] = e->a;
  if (e->b) ae[argcount++] = e->b;
  if (e->c) ae[argcount++] = e->c;
  if (e->d) ae[argcount++] = e->d;
  e->kind = func->primitive;
  if (argcount == func->n_args && C->errors == 0) {
    int ac[10] = { 0 };
    for (int i = 0; i < argcount; i++) {
      int count = func->arg_var[i];
      if (count == 0) {
        count = func->arg_count[i];
      } else {
        if (ac[count] == 0) ac[count] = ae[i]->count;
        count = ac[count];
      }
      if (ae[i]->type == 1 && func->arg_type[i] == 2) sc__promote_type(C, &ae[i]);
      if (ae[i]->type != func->arg_type[i]) sc__error(C, "wrong type for argument %d of function \"%s\"", i + 1, func->name);
      if (ae[i]->count != count) sc__error(C, "wrong count for argument %d of function \"%s\"", i + 1, func->name);
    }
    e->type = func->result_type;
    int count = func->result_var;
    if (count > 0)
      count = ac[count];
    else
      count = func->result_count;
    e->a = ae[0];
    e->b = ae[1];
    e->c = ae[2];
    e->d = ae[3];
    e->count = count;
  } else {
    sc__error(C, "wrong number of arguments for function \"%s\"", func->name);
  }
}

static sc_expr *sc__name(sc_comp *C, int cmd)
{
  char name[256];
  sc__scan_name(C, name);
  sc_expr *e = sc__new_expr(C, cmd, NULL, NULL, NULL, 0);
  e->u.symbol = script_symbol_add(C->ctx, name);
  if (!e->u.symbol) sc__fatal(C, "out of memory");
  e->count = e->u.symbol->ccount;
  e->type = e->u.symbol->ctype;
  e->range0 = 0;
  e->range1 = e->count;
  int checkrange = 1;
  if (e->count > 255) sc__error(C, "array too large");
  if (cmd == SC_GETVARR || cmd == SC_SETVARR) {
    if (e->u.symbol->ctype == 0) {
      sc__error(C, "unknown symbol \"%s\"", name);
      return e;
    }
  }
  if (cmd == SC_GETVARR && e->u.symbol->value) {
    const script_func *func = e->u.symbol->value->func;
    const script_spline *spl = e->u.symbol->value->spline;
    if (func) {
      sc__match(C, '(');
      if (C->token != ')') {
        e->a = sc__expr(C);
        if (sc__if_token(C, ',')) e->b = sc__expr(C);
        if (sc__if_token(C, ',')) e->c = sc__expr(C);
        if (sc__if_token(C, ',')) e->d = sc__expr(C);
      }
      sc__check_func(C, e, func);
      sc__match(C, ')');
    }
    if (spl) {
      sc__match(C, '(');
      e->a = sc__expr(C);
      if (e->a->type == 1) sc__promote_type(C, &e->a);
      if (e->a->count != 1) sc__error(C, "scalar only");
      e->kind = SC_SPLINE;
      sc__match(C, ')');
      e->type = 2;
      e->count = spl->count;
      checkrange = 0; /* not implemented in the original either: use the postfix [] */
    }
  }
  if (checkrange) {
    int r0, r1;
    sc_expr *ei;
    if (C->token == '[' || C->token == '.') {
      sc__range(C, &r0, &r1, &ei);
      if (ei) {
        e = sc__new_expr(C, SC_INDEX, e, ei, NULL, 0);
        e->type = e->a->type;
        e->count = 1;
      } else {
        e->range0 = r0;
        e->range1 = r1;
        e->count = r1 - r0;
      }
    }
  }
  return e;
}

static sc_expr *sc__literal(sc_comp *C, int type, int count)
{
  sc_expr *e = sc__new_expr(C, SC_LITERAL, NULL, NULL, NULL, count);
  e->type = type;
  e->count = 1;
  return e;
}

static sc_expr *sc__value(sc_comp *C)
{
  sc__enter(C);
  sc_expr *e = NULL;
  if (sc__if_token(C, '-')) {
    e = sc__new_expr_ct(C, SC_NEG, sc__value(C), NULL, NULL, 0);
    sc__leave(C);
    return e;
  }
  if (sc__if_token(C, '!')) {
    e = sc__new_expr_ct(C, SC_NOT, sc__value(C), NULL, NULL, 0);
    sc__leave(C);
    return e;
  }
  if (sc__if_token(C, '?')) {
    e = sc__new_expr_ct(C, SC_NOTNOT, sc__value(C), NULL, NULL, 0);
    sc__leave(C);
    return e;
  }

  if (sc__if_token(C, '(')) {
    e = sc__expr(C);
    sc__match(C, ')');
  } else if (sc__if_token(C, '[')) {
    e = sc__expr(C);
    while (sc__if_token(C, ',')) {
      e = sc__new_expr(C, SC_CAT, e, sc__expr(C), NULL, 0);
      if (C->errors == 0) {
        if (e->a->type == 0) sc__error(C, "no type");
        if (e->a->type != e->b->type) {
          if (e->a->type == 1)
            sc__promote_type(C, &e->a);
          else if (e->b->type == 1)
            sc__promote_type(C, &e->b);
          else
            sc__error(C, "type error");
        }
        e->type = e->a->type;
        e->count = e->a->count + e->b->count;
        if (e->count > 255) sc__error(C, "array too large");
      }
    }
    sc__match(C, ']');
  } else if (C->token == TOK_INTV) {
    e = sc__literal(C, SCRIPT_INT, 1);
    e->u.literal[0] = (uint32_t)sc__scan_int(C);
  } else if (C->token == TOK_FLOATV) {
    e = sc__literal(C, SCRIPT_FLOAT, 1);
    const float f = sc__scan_float(C);
    memcpy(&e->u.literal[0], &f, 4);
  } else if (C->token == TOK_STRINGV) {
    sc__error(C, "strings are not supported");
    sc__scan(C);
  } else if (C->token == TOK_NAME) {
    e = sc__name(C, SC_GETVARR);
  } else if (sc__if_token(C, TOK_PI)) {
    e = sc__literal(C, SCRIPT_FLOAT, 2);
    const float f = GM_PIF;
    memcpy(&e->u.literal[0], &f, 4);
  } else if (sc__if_token(C, TOK_PI2)) {
    e = sc__literal(C, SCRIPT_FLOAT, 1);
    const float f = GM_PI2F;
    memcpy(&e->u.literal[0], &f, 4);
  } else if (sc__if_token(C, TOK_INT)) {
    sc__match(C, '(');
    e = sc__expr(C);
    if (e->type == SCRIPT_INT) {
      /* ok */
    } else if (e->type == SCRIPT_FLOAT) {
      e = sc__new_expr(C, SC_FTOI, e, NULL, NULL, 0);
      e->type = SCRIPT_INT;
      e->count = e->a->count;
    } else {
      sc__error(C, "type error");
    }
    sc__match(C, ')');
  } else if (sc__if_token(C, TOK_FLOAT)) {
    sc__match(C, '(');
    e = sc__expr(C);
    if (e->type == SCRIPT_FLOAT) {
      /* ok */
    } else if (e->type == SCRIPT_INT) {
      e = sc__new_expr(C, SC_ITOF, e, NULL, NULL, 0);
      e->type = SCRIPT_FLOAT;
      e->count = e->a->count;
    } else {
      sc__error(C, "type error");
    }
    sc__match(C, ')');
  } else {
    sc__error(C, "value expected");
  }

  if (C->token == '[') { /* postfixes */
    int r0, r1;
    sc_expr *ei;
    sc__range(C, &r0, &r1, &ei);
    if (!e) e = sc__literal(C, SCRIPT_FLOAT, 1);
    if (ei) {
      e = sc__new_expr(C, SC_INDEX, e, ei, NULL, 0);
      e->type = e->a->type;
      e->count = 1;
    } else {
      e = sc__new_expr_ct(C, SC_SPLICE, e, NULL, NULL, 0);
      e->range0 = r0;
      e->range1 = r1;
      e->count = r1 - r0;
    }
  }
  if (!e) {
    e = sc__literal(C, SCRIPT_FLOAT, 1);
    e->type = 2;
    e->count = 1;
  }
  sc__leave(C);
  return e;
}

/* BinaryOp: operator token -> code, priority and the modes of allowed types:
   0x1 int, 0x2 float, 0x4 string, 0x8 color; 0x100 scalar result (dot), 0x200 int result (compare), 0x400 scalar only */
static int sc__binary_op(int token, int *pri, int *mode)
{
  *mode = 0;
  switch (token) {
  case '*':
    *pri = 1;
    *mode = 0x0003;
    return SC_MUL;
  case '/':
    *pri = 1;
    *mode = 0x0003;
    return SC_DIV;
  case '%':
    *pri = 1;
    *mode = 0x0003;
    return SC_MOD;
  case 0xb0:
    *pri = 1;
    *mode = 0x0103;
    return SC_DOT;
  case TOK_TILDETILDE:
    *pri = 2;
    *mode = 0x000f;
    return SC_CAT;
  case '+':
    *pri = 3;
    *mode = 0x0007;
    return SC_ADD;
  case '-':
    *pri = 3;
    *mode = 0x0003;
    return SC_SUB;
  case TOK_SHIFTL:
    *pri = 4;
    *mode = 0x0001;
    return SC_SHIFTL;
  case TOK_SHIFTR:
    *pri = 4;
    *mode = 0x0001;
    return SC_SHIFTR;
  case TOK_ROLL:
    *pri = 4;
    *mode = 0x0001;
    return SC_ROLL;
  case TOK_ROLR:
    *pri = 4;
    *mode = 0x0001;
    return SC_ROLR;
  case '&':
    *pri = 4;
    *mode = 0x0401;
    return SC_BINAND;
  case '^':
    *pri = 5;
    *mode = 0x0401;
    return SC_BINXOR;
  case '|':
    *pri = 6;
    *mode = 0x0401;
    return SC_BINOR;
  case '~':
    *pri = 7;
    *mode = 0x0003;
    return SC_TILDE;
  case '>':
    *pri = 8;
    *mode = 0x0703;
    return SC_GT;
  case '<':
    *pri = 8;
    *mode = 0x0703;
    return SC_LT;
  case TOK_GE:
    *pri = 8;
    *mode = 0x0703;
    return SC_GE;
  case TOK_LE:
    *pri = 8;
    *mode = 0x0703;
    return SC_LE;
  case TOK_EQ:
    *pri = 9;
    *mode = 0x0703;
    return SC_EQ;
  case TOK_NE:
    *pri = 9;
    *mode = 0x0703;
    return SC_NE;
  case TOK_LOGAND:
    *pri = 10;
    *mode = 0x0401;
    return SC_BINAND;
  case TOK_LOGOR:
    *pri = 11;
    *mode = 0x0401;
    return SC_BINOR;
  case '?':
    *pri = 12;
    *mode = 0x000f;
    return SC_COND;
  }
  return 0;
}

enum { SC_EXPRLEVEL = 12 };

static sc_expr *sc__expr(sc_comp *C) { return sc__expr_r(C, SC_EXPRLEVEL); }

static sc_expr *sc__expr_r(sc_comp *C, int maxlevel)
{
  int op, pri, mode, level;
  sc__enter(C);
  sc_expr *e = sc__value(C);
  for (level = 1; level <= maxlevel; level++) {
    while (!C->errors) {
      op = sc__binary_op(C->token, &pri, &mode);
      if (!op || pri != level) break;
      sc__scan(C);
      if (op == SC_MOD && e->type == SCRIPT_STRING) op = SC_PRINT;

      if (op == SC_COND) {
        sc_expr *c = e;
        sc_expr *a = sc__expr_r(C, level - 1);
        sc__match(C, ':');
        sc_expr *b = sc__expr_r(C, level - 1);
        e = sc__new_expr(C, op, a, b, c, 0); /* c ? a : b */
        if (C->errors == 0) {
          if (e->a->type == 0) sc__error(C, "no type");
          if (e->b->type != e->a->type) sc__error(C, "type mismatch");
          if (e->b->count != e->a->count) sc__error(C, "count mismatch");
          if (e->c->type != 1) sc__error(C, "int only");
          if (e->c->count != 1) sc__error(C, "scalar only");
          e->type = e->a->type;
          e->count = e->a->count;
        }
      } else if (op == SC_TILDE) {
        e = sc__new_expr(C, 0, e, NULL, NULL, 0);
        char name[256];
        const script_func *func = NULL;
        sc__scan_name(C, name);
        script_symbol *sym = script_symbol_add(C->ctx, name);
        if (!sym || !sym->value || !sym->value->func)
          sc__error(C, "after tilde, \"%s\" is not a function", name);
        else
          func = sym->value->func;
        if (sc__if_token(C, '(')) {
          e->b = sc__expr(C);
          if (sc__if_token(C, ',')) e->c = sc__expr(C);
          sc__match(C, ')');
        }
        if (C->errors == 0 && func) sc__check_func(C, e, func);
        level = 1;
      } else if (op == SC_CAT) {
        e = sc__new_expr(C, op, e, sc__expr_r(C, level - 1), NULL, 0);
        if (e->a->type != e->b->type) sc__error(C, "type mismatch");
        e->type = e->a->type;
        e->count = e->a->count + e->b->count;
        if (e->count > 255) sc__error(C, "array too large");
      } else if (op == SC_PRINT) {
        sc__error(C, "print (the string % operator) is not supported");
      } else {
        e = sc__new_expr_ct(C, op, e, sc__expr_r(C, level - 1), NULL, 0);
        if (!(mode & 0x0001) && e->type == SCRIPT_INT) sc__error(C, "type int not allowed for this operation");
        if (!(mode & 0x0002) && e->type == SCRIPT_FLOAT) sc__error(C, "type float not allowed for this operation");
        if (!(mode & 0x0004) && e->type == SCRIPT_STRING) sc__error(C, "type strign not allowed for this operation");
        if (!(mode & 0x0008) && e->type == SCRIPT_COLOR) sc__error(C, "type color not allowed for this operation");
        if (mode & 0x0100) e->count = 1;
        if (mode & 0x0200) e->type = SCRIPT_INT; /* the original does this for float operands too: the comparison is then compiled as an INT one */
        if ((mode & 0x0400) && e->count != 1) sc__error(C, "scalar required");
      }
    }
  }
  sc__leave(C);
  return e;
}

/* ---- statements ---- */

static sc_expr *sc__assign_to_ab(sc_comp *C, sc_expr *a, sc_expr *b)
{
  /* b = a; a is evaluated first */
  sc_expr *e = sc__new_expr(C, SC_ASSIGN, a, b, NULL, 0);
  if (C->errors == 0) {
    if (e->b->type == SCRIPT_COLOR && e->a->type != SCRIPT_COLOR) {
      if (e->a->type == SCRIPT_INT) sc__promote_type(C, &e->a);
      if (e->a->count == 1) sc__promote_count(C, &e->a, 4);
      if (e->a->type == SCRIPT_FLOAT && e->a->count == 4) {
        e->a = sc__new_expr(C, SC_FTOC, e->a, NULL, NULL, 0);
        e->a->type = SCRIPT_COLOR;
        e->a->count = 1;
      }
    }
    if (e->b->type != SCRIPT_COLOR && e->a->type == SCRIPT_COLOR && e->a->count == 1) {
      e->a = sc__new_expr(C, SC_CTOF, e->a, NULL, NULL, 0);
      e->a->type = SCRIPT_FLOAT;
      e->a->count = 4;
    }
    if (e->a->type != e->b->type) {
      if (e->a->type == 1) sc__promote_type(C, &e->a); /* a is the source; the destination cannot be promoted */
    }
    if (e->b->count > 1 && e->a->count == 1) sc__promote_count(C, &e->a, e->b->count);
    if (e->a->type != e->b->type) sc__error(C, "type mismatch");
    if (e->a->count != e->b->count) sc__error(C, "count mismatch");
  }
  return e;
}

static sc_expr *sc__assign_to(sc_comp *C, sc_expr *b) { return sc__assign_to_ab(C, sc__expr(C), b); }

static sc_stat *sc__assign(sc_comp *C)
{
  sc_expr *a = sc__name(C, SC_SETVARR);
  sc_stat *r = sc__new_stat(C, STAT_ASSIGN);
  sc__match(C, '=');
  r->expr = sc__assign_to(C, a);
  sc__match(C, ';');
  return r;
}

static sc_stat *sc__var_def(sc_comp *C, int mode) /* 0 local, 1 global, 2 import */
{
  int type = 0, count = 1;
  char names[16][256];
  int n_names = 0;
  do {
    char name[256];
    sc__scan_name(C, name);
    if (n_names < 16)
      memcpy(names[n_names++], name, sizeof name);
    else
      sc__error(C, "too many names");
  } while (!C->errors && sc__if_token(C, ','));
  sc__if_token(C, ',');
  sc__match(C, ':');
  if (sc__if_token(C, TOK_INT))
    type = SCRIPT_INT;
  else if (sc__if_token(C, TOK_FLOAT))
    type = SCRIPT_FLOAT;
  else if (sc__if_token(C, TOK_STRING)) {
    type = SCRIPT_STRING;
    sc__error(C, "strings are not supported");
  } else if (sc__if_token(C, TOK_COLOR))
    type = SCRIPT_COLOR;
  else
    sc__error(C, "unknown type");
  if (sc__if_token(C, '[')) {
    count = sc__scan_int(C);
    sc__match(C, ']');
    if (count < 1 || count > 255) { /* the original's test is `count<1 && count>255`, which is never true */
      sc__error(C, "array dimension out of range, %d", count);
      count = 1;
    }
  }
  sc_expr *initexpr = NULL;
  if (sc__if_token(C, '=')) initexpr = sc__expr(C);
  sc__match(C, ';');

  sc_stat *block = sc__new_stat(C, STAT_BLOCK);
  sc_stat **next = &block->child;
  for (int i = 0; i < n_names; i++) {
    if (mode != 2) {
      sc_stat *r = sc__new_stat(C, mode == 1 ? STAT_GLOBAL : STAT_LOCAL);
      *next = r;
      next = &r->next;
      r->expr = sc__new_expr(C, 0, NULL, NULL, NULL, 0);
      r->expr->u.symbol = script_symbol_add(C->ctx, names[i]);
      if (!r->expr->u.symbol) sc__fatal(C, "out of memory");
      r->expr->u.symbol->ctype = type;
      r->expr->u.symbol->ccount = count;
      r->expr->type = type;
      r->expr->count = count;
      if (initexpr) {
        sc_expr *e = sc__new_expr(C, SC_SETVARR, NULL, NULL, NULL, 0);
        e->u.symbol = r->expr->u.symbol;
        e->count = e->u.symbol->ccount;
        e->type = e->u.symbol->ctype;
        e->range0 = 0;
        e->range1 = e->count;
        r->expr->a = sc__assign_to_ab(C, initexpr, e);
      }
    } else {
      sc_stat *r = sc__new_stat(C, STAT_IMPORT);
      *next = r;
      next = &r->next;
      r->expr = sc__new_expr(C, SC_IMPORT, NULL, NULL, NULL, 0);
      r->expr->u.symbol = script_symbol_add(C->ctx, names[i]);
      if (!r->expr->u.symbol) sc__fatal(C, "out of memory");
      r->expr->u.symbol->ctype = type;
      r->expr->u.symbol->ccount = count;
      r->expr->type = type;
      r->expr->count = count;
      if (initexpr) {
        if (initexpr->type == SCRIPT_INT && type == SCRIPT_FLOAT) {
          initexpr = sc__new_expr(C, SC_ITOF, initexpr, NULL, NULL, 0);
          initexpr->type = SCRIPT_FLOAT;
          initexpr->count = initexpr->a->count;
        }
        if (initexpr->type != type || initexpr->count != count) sc__error(C, "type mismatch");
        r->expr->kind = SC_IMPORTDEFAULT;
        r->expr->a = initexpr;
      }
    }
  }
  return block;
}

static sc_stat *sc__statement(sc_comp *C);

static sc_stat *sc__block(sc_comp *C)
{
  sc__enter(C);
  sc_stat *r;
  if (sc__if_token(C, '{')) {
    r = sc__new_stat(C, STAT_BLOCK);
    sc_stat **p = &r->child;
    while (!C->errors && !sc__if_token(C, '}')) {
      if (C->token == TOK_END) {
        sc__error(C, "syntax error: `}' expected");
        break;
      }
      sc_stat *s = sc__statement(C);
      *p = s;
      p = &s->next;
    }
  } else {
    r = sc__statement(C);
  }
  sc__leave(C);
  return r;
}

static void sc__check_cond(sc_comp *C, sc_expr *e)
{
  if (C->errors) return;
  if (e->type != 1) sc__error(C, "only integer");
  if (e->count != 1) sc__error(C, "only scalar");
}

static sc_stat *sc__if(sc_comp *C)
{
  sc_stat *r = sc__new_stat(C, STAT_IF);
  sc__match(C, TOK_IF);
  sc__match(C, '(');
  r->expr = sc__expr(C);
  sc__match(C, ')');
  if (C->errors) return r;
  sc__check_cond(C, r->expr);
  r->child = sc__block(C);
  if (sc__if_token(C, TOK_ELSE)) r->alt = sc__block(C);
  return r;
}

static sc_stat *sc__do(sc_comp *C)
{
  sc_stat *r = sc__new_stat(C, STAT_DO);
  sc__match(C, TOK_DO);
  r->child = sc__block(C);
  sc__match(C, TOK_WHILE);
  sc__match(C, '(');
  r->expr = sc__expr(C);
  sc__match(C, ')');
  sc__match(C, ';');
  sc__check_cond(C, r->expr);
  return r;
}

static sc_stat *sc__while(sc_comp *C)
{
  sc_stat *r = sc__new_stat(C, STAT_WHILE);
  sc__match(C, TOK_WHILE);
  sc__match(C, '(');
  r->expr = sc__expr(C);
  sc__match(C, ')');
  if (C->errors) return r;
  sc__check_cond(C, r->expr);
  r->child = sc__block(C);
  return r;
}

static sc_stat *sc__statement(sc_comp *C)
{
  sc__enter(C);
  sc_stat *r;
  switch (C->token) {
  case TOK_IF: r = sc__if(C); break;
  case TOK_DO: r = sc__do(C); break;
  case TOK_WHILE: r = sc__while(C); break;
  case TOK_NAME: {
    const int c = sc__dirty_peek(C);
    if (c == ':' || c == ',')
      r = sc__var_def(C, 0);
    else
      r = sc__assign(C);
    break;
  }
  case TOK_GLOBAL:
    sc__match(C, TOK_GLOBAL);
    r = sc__var_def(C, 1);
    break;
  case TOK_IMPORT:
    sc__match(C, TOK_IMPORT);
    r = sc__var_def(C, 2);
    break;
  default: r = sc__assign(C); break;
  }
  sc__leave(C);
  return r;
}

static sc_stat *sc__global(sc_comp *C)
{
  sc_stat *r = sc__new_stat(C, STAT_BLOCK);
  sc_stat **p = &r->child;
  while (!C->errors && C->token != TOK_END) {
    sc_stat *s = sc__statement(C);
    *p = s;
    p = &s->next;
  }
  return r;
}

/* ---- constant folding (ConstFold): after parsing, before output ---- */

static float sc__lit_f(const sc_expr *e, int i)
{
  float f;
  memcpy(&f, &e->u.literal[i], 4);
  return f;
}
static int32_t sc__lit_i(const sc_expr *e, int i) { return (int32_t)e->u.literal[i]; }
static int32_t sc__ftoi(float f) { return (f > -2147483648.0f && f < 2147483648.0f) ? (int32_t)f : INT32_MIN; } /* what x86 cvttss2si does */

static void sc__const_fold(sc_comp *C, sc_expr *e)
{
  if (e->a) sc__const_fold(C, e->a);
  if (e->b) sc__const_fold(C, e->b);
  if (e->c) sc__const_fold(C, e->c);
  if (e->d) sc__const_fold(C, e->d);
  if (e->a && e->a->kind != SC_LITERAL) return;
  if (e->b && e->b->kind != SC_LITERAL) return;
  if (e->c && e->c->kind != SC_LITERAL) return;
  if (e->d && e->d->kind != SC_LITERAL) return;

  if (e->kind == SC_GETVARR && e->range0 == 0 && e->range1 == e->count) e->kind = SC_GETVAR;
  if (e->kind == SC_SETVARR && e->range0 == 0 && e->range1 == e->count) e->kind = SC_SETVAR;
  if (e->kind == SC_CLEARVARR && e->range0 == 0 && e->range1 == e->count) e->kind = SC_CLEARVAR;

  if (e->kind == SC_CAT) {
    const int type = e->type, ca = e->a->count, cb = e->b->count;
    uint32_t *val = (uint32_t *)sc__alloc(C, sizeof(uint32_t) * (size_t)(ca + cb));
    for (int i = 0; i < ca; i++) val[i] = e->a->u.literal[i];
    for (int i = 0; i < cb; i++) val[ca + i] = e->b->u.literal[i];
    memset(e, 0, sizeof *e);
    e->u.literal = val;
    e->kind = SC_LITERAL;
    e->type = type;
    e->count = ca + cb;
    return;
  }
  if (e->kind == SC_DUP) {
    const int type = e->type, max = e->count;
    uint32_t *val = (uint32_t *)sc__alloc(C, sizeof(uint32_t) * (size_t)max);
    for (int i = 0; i < max; i++) val[i] = e->a->u.literal[0];
    memset(e, 0, sizeof *e);
    e->kind = SC_LITERAL;
    e->type = type;
    e->count = max;
    e->u.literal = val;
    return;
  }
  if (e->count > 0) {
    const int max = e->count;
    int type = e->type;
    if (type == SCRIPT_INT) {
      int32_t a = 0, b = 0;
      uint32_t *val = (uint32_t *)sc__alloc(C, sizeof(uint32_t) * (size_t)max);
      for (int i = 0; i < max; i++) {
        if (e->a) a = sc__lit_i(e->a, i);
        if (e->b) b = sc__lit_i(e->b, i);
        const uint32_t ua = (uint32_t)a, ub = (uint32_t)b;
        switch (e->kind) {
        case SC_ADD: val[i] = ua + ub; break;
        case SC_SUB: val[i] = ua - ub; break;
        case SC_MUL: val[i] = ua * ub; break;
        case SC_DIV:
          if (b == 0 || (a == INT32_MIN && b == -1)) return;
          val[i] = (uint32_t)(a / b);
          break;
        case SC_MOD:
          if (b == 0 || (a == INT32_MIN && b == -1)) return;
          val[i] = (uint32_t)(a % b);
          break;
        case SC_SHIFTL: val[i] = ua << (ub & 31); break;
        case SC_SHIFTR: val[i] = (uint32_t)(a >> (ub & 31)); break;
        case SC_ROLL: val[i] = (ua << (ub & 31)) | (uint32_t)(a >> ((32 - ub) & 31)); break;
        case SC_ROLR: val[i] = (uint32_t)(a >> (ub & 31)) | (ua << ((32 - ub) & 31)); break;
        case SC_LOGAND: val[i] = a && b; break;
        case SC_LOGOR: val[i] = a || b; break;
        case SC_BINAND: val[i] = ua & ub; break;
        case SC_BINOR: val[i] = ua | ub; break;
        case SC_BINXOR: val[i] = ua ^ ub; break;
        case SC_EQ: val[i] = (a == b); break;
        case SC_NE: val[i] = (a != b); break;
        case SC_GT: val[i] = (a > b); break;
        case SC_GE: val[i] = (a >= b); break;
        case SC_LT: val[i] = (a < b); break;
        case SC_LE: val[i] = (a <= b); break;
        case SC_NEG: val[i] = 0u - ua; break;
        case SC_FTOI: val[i] = (uint32_t)sc__ftoi(sc__lit_f(e->a, i)); break;
        case SC_NOT: val[i] = !a; break;
        case SC_NOTNOT: val[i] = !!a; break;
        default: return;
        }
      }
      memset(e, 0, sizeof *e);
      e->kind = SC_LITERAL;
      e->type = 1;
      e->count = max;
      e->u.literal = val;
    } else if (type == SCRIPT_FLOAT) {
      float a = 0, b = 0;
      float *val = (float *)sc__alloc(C, sizeof(uint32_t) * (size_t)max);
      uint32_t *uval = (uint32_t *)val;
      for (int i = 0; i < max; i++) {
        if (e->a) a = sc__lit_f(e->a, i);
        if (e->b) b = sc__lit_f(e->b, i);
        switch (e->kind) {
        case SC_ADD: val[i] = a + b; break;
        case SC_SUB: val[i] = a - b; break;
        case SC_MUL: val[i] = a * b; break;
        case SC_DIV: val[i] = a / b; break;
        case SC_MOD: val[i] = gm_modf(a, b); break;
        case SC_EQ:
          uval[i] = (a == b);
          type = 1;
          break;
        case SC_NE:
          uval[i] = (a != b);
          type = 1;
          break;
        case SC_GT:
          uval[i] = (a > b);
          type = 1;
          break;
        case SC_GE:
          uval[i] = (a >= b);
          type = 1;
          break;
        case SC_LT:
          uval[i] = (a < b);
          type = 1;
          break;
        case SC_LE:
          uval[i] = (a <= b);
          type = 1;
          break;
        case SC_ITOF: val[i] = (float)sc__lit_i(e->a, i); break;
        default: return;
        }
      }
      memset(e, 0, sizeof *e);
      e->kind = SC_LITERAL;
      e->type = type;
      e->count = max;
      e->u.literal = uval;
    }
  }
}

static void sc__const_fold_stat(sc_comp *C, sc_stat *st)
{
  switch (st->kind) {
  case STAT_BLOCK:
    for (st = st->child; st; st = st->next) sc__const_fold_stat(C, st);
    break;
  case STAT_LOCAL:
  case STAT_GLOBAL:
    if (st->expr->a) sc__const_fold(C, st->expr->a);
    break;
  case STAT_ASSIGN: sc__const_fold(C, st->expr); break;
  case STAT_IF:
    sc__const_fold(C, st->expr);
    if (st->alt) sc__const_fold_stat(C, st->alt);
    if (st->child) sc__const_fold_stat(C, st->child);
    if (st->expr->kind == SC_LITERAL) {
      st->kind = STAT_BLOCK;
      if (!(int32_t)st->expr->u.literal[0]) st->child = st->alt;
      st->alt = NULL;
    }
    break;
  case STAT_DO:
  case STAT_WHILE:
    sc__const_fold_stat(C, st->child);
    sc__const_fold(C, st->expr);
    break;
  }
}

/* ---- output ---- */

static uint32_t sc__makecmd(int cmd, int type, int count)
{ return (uint32_t)(cmd & 0xff) | ((uint32_t)(type & 0xff) << 8) | ((uint32_t)(count & 0xffff) << 16); }

static void sc__emit(sc_comp *C, uint32_t w)
{
  if (C->index >= SCRIPT_CODE_MAX - 1) sc__fatal(C, "script too large");
  C->code[C->index++] = w;
}

static int sc__symbol_index(sc_comp *C, const script_symbol *sym)
{
  for (int i = 0; i < C->ctx->n_symbols; i++)
    if (C->ctx->symbols[i] == sym) return i;
  sc__fatal(C, "unknown symbol");
  return 0;
}

static void sc__output_expr(sc_comp *C, sc_expr *e)
{
  sc__enter(C);
  if (e->a) sc__output_expr(C, e->a);
  if (e->b) sc__output_expr(C, e->b);
  if (e->c) sc__output_expr(C, e->c);
  if (e->d) sc__output_expr(C, e->d);
  switch (e->kind) {
  case SC_ADD:
  case SC_SUB:
  case SC_MUL:
  case SC_DIV:
  case SC_MOD:
  case SC_NEG:
  case SC_FTOI:
  case SC_ITOF:
  case SC_FTOC:
  case SC_CTOF:
  case SC_NOT:
  case SC_SHIFTL:
  case SC_SHIFTR:
  case SC_ROLL:
  case SC_ROLR:
  case SC_NOTNOT:
  case SC_LOGAND:
  case SC_LOGOR:
  case SC_BINAND:
  case SC_BINOR:
  case SC_BINXOR:
  case SC_EQ:
  case SC_NE:
  case SC_GT:
  case SC_GE:
  case SC_LT:
  case SC_LE:
  case SC_COND:
  case SC_CAT:
  case SC_DUP:
  case SC_ABS:
  case SC_SIGN:
  case SC_MAX:
  case SC_MIN:
  case SC_SIN:
  case SC_COS:
  case SC_SIN1:
  case SC_COS1:
  case SC_TAN:
  case SC_ATAN:
  case SC_ATAN2:
  case SC_SQRT:
  case SC_POW:
  case SC_EXP:
  case SC_LOG:
  case SC_SMOOTHSTEP:
  case SC_RAMPUP:
  case SC_RAMPDOWN:
  case SC_TRIANGLE:
  case SC_PULSE:
  case SC_EXPEASE:
  case SC_FADEINOUT:
  case SC_NOISE:
  case SC_PERLINNOISE:
  case SC_CLAMP:
  case SC_NORMALIZE:
  case SC_MAP: sc__emit(C, sc__makecmd(e->kind, e->type, e->count)); break;
  case SC_LENGTH:
  case SC_DOT: sc__emit(C, sc__makecmd(e->kind, e->type, e->a->count)); break;
  case SC_LITERAL:
    sc__emit(C, sc__makecmd(e->kind, e->type, e->count));
    for (int i = 0; i < e->count; i++) sc__emit(C, e->u.literal[i]);
    break;
  case SC_GETVARR:
  case SC_SETVARR:
    sc__emit(C, sc__makecmd(e->kind, e->type, e->count));
    sc__emit(C, (uint32_t)e->range0 | ((uint32_t)e->range1 << 16));
    sc__emit(C, (uint32_t)sc__symbol_index(C, e->u.symbol));
    break;
  case SC_GETVAR:
  case SC_SETVAR:
  case SC_SPLINE:
    sc__emit(C, sc__makecmd(e->kind, e->type, e->count));
    sc__emit(C, (uint32_t)sc__symbol_index(C, e->u.symbol));
    break;
  case SC_INDEX: sc__emit(C, sc__makecmd(e->kind, e->a->type, e->a->count)); break;
  case SC_SPLICE:
    sc__emit(C, sc__makecmd(e->kind, e->type, e->a->count));
    sc__emit(C, (uint32_t)e->range0 | ((uint32_t)e->range1 << 16));
    break;
  case SC_ASSIGN: break;
  default: sc__fatal(C, "unknown opcode");
  }
  sc__leave(C);
}

static void sc__patch(sc_comp *C, int cmdindex, int target)
{
  const int dist = target - (cmdindex + 1);
  if (dist < -0x8000 || dist > 0x7fff) sc__error(C, "branch out of range");
  C->code[cmdindex] = (C->code[cmdindex] & 0x0000ffffu) | ((uint32_t)dist << 16);
}

static void sc__output_stat(sc_comp *C, sc_stat *st)
{
  sc__enter(C);
  switch (st->kind) {
  case STAT_BLOCK:
    for (st = st->child; st; st = st->next) sc__output_stat(C, st);
    break;
  case STAT_LOCAL:
  case STAT_GLOBAL:
    sc__emit(C, sc__makecmd(st->kind == STAT_LOCAL ? SC_MAKELOCAL : SC_MAKEGLOBAL, st->expr->type, st->expr->count));
    sc__emit(C, (uint32_t)sc__symbol_index(C, st->expr->u.symbol));
    if (st->expr->a) sc__output_expr(C, st->expr->a);
    break;
  case STAT_IMPORT:
    sc__error(C, "import is not supported"); /* imports bind variables the host registered by name; no node of the production does */
    break;
  case STAT_ASSIGN: sc__output_expr(C, st->expr); break;
  case STAT_IF:
    sc__output_expr(C, st->expr);
    if (st->alt) {
      const int p0 = C->index;
      sc__emit(C, sc__makecmd(SC_BF, 0, 1));
      sc__output_stat(C, st->child);
      const int p1 = C->index;
      sc__emit(C, sc__makecmd(SC_B, 0, 1));
      sc__patch(C, p0, C->index);
      sc__output_stat(C, st->alt);
      sc__patch(C, p1, C->index);
    } else {
      const int p0 = C->index;
      sc__emit(C, sc__makecmd(SC_BF, 0, 1));
      sc__output_stat(C, st->child);
      sc__patch(C, p0, C->index);
    }
    break;
  case STAT_DO: {
    const int p0 = C->index;
    sc__output_stat(C, st->child);
    sc__output_expr(C, st->expr);
    const int at = C->index;
    sc__emit(C, sc__makecmd(SC_BT, 0, 1));
    sc__patch(C, at, p0);
    break;
  }
  case STAT_WHILE: {
    const int p1 = C->index;
    sc__emit(C, sc__makecmd(SC_B, 0, 1));
    const int p0 = C->index;
    sc__output_stat(C, st->child);
    sc__patch(C, p1, C->index);
    sc__output_expr(C, st->expr);
    const int at = C->index;
    sc__emit(C, sc__makecmd(SC_BT, 0, 1));
    sc__patch(C, at, p0);
    break;
  }
  default: break;
  }
  sc__leave(C);
}

/* ScriptCompiler::Parse: returns the code (SCRIPT_MALLOC'd, *words long) or NULL with the message in `err` */
static uint32_t *sc__parse(script_ctx *ctx, const char *src, uint32_t *words, char *err)
{
  sc_comp *volatile C = (sc_comp *)SCRIPT_MALLOC(sizeof *C);
  uint32_t *result = NULL;
  if (!C) {
    snprintf(err, SCRIPT_ERROR_MAX, "out of memory");
    return NULL;
  }
  memset(C, 0, sizeof *C);
  C->ctx = ctx;
  C->s = src;
  C->line = 1;
  C->begin_of_file = 1;
  C->code = (uint32_t *)SCRIPT_MALLOC(sizeof(uint32_t) * SCRIPT_CODE_MAX);
  if (!C->code) {
    snprintf(err, SCRIPT_ERROR_MAX, "out of memory");
    SCRIPT_FREE(C);
    return NULL;
  }
  if (!setjmp(C->fatal)) {
    /* UpdateCType: the compiler's view of the symbols is what is bound now */
    for (int i = 0; i < ctx->n_symbols; i++) {
      script_symbol *sym = ctx->symbols[i];
      sym->ctype = sym->value ? sym->value->type : 0;
      sym->ccount = sym->value ? sym->value->count : 0;
    }
    sc__scan(C);
    sc_stat *stat = sc__global(C);
    if (C->errors == 0) {
      sc__const_fold_stat(C, stat);
      sc__output_stat(C, stat);
      sc__emit(C, sc__makecmd(SC_STOP, 0, 1));
    }
  }
  if (C->errors == 0) {
    result = (uint32_t *)SCRIPT_MALLOC(sizeof(uint32_t) * (size_t)C->index);
    if (result) {
      memcpy(result, C->code, sizeof(uint32_t) * (size_t)C->index);
      *words = (uint32_t)C->index;
    } else {
      snprintf(err, SCRIPT_ERROR_MAX, "out of memory");
    }
  } else {
    snprintf(err, SCRIPT_ERROR_MAX, "%s", C->errmsg);
  }
  while (C->pool) {
    script_chunk *next = C->pool->next;
    SCRIPT_FREE(C->pool);
    C->pool = next;
  }
  SCRIPT_FREE(C->code);
  SCRIPT_FREE(C);
  return result;
}

/* ---- the virtual machine (ScriptExecute) ---- */

static float script__f(uint32_t w)
{
  float f;
  memcpy(&f, &w, 4);
  return f;
}
static uint32_t script__w(float f)
{
  uint32_t w;
  memcpy(&w, &f, 4);
  return w;
}

static float script__exp_ease(float x)
{
  if (x < 1.0f) {
    return x - (1.0f - gm_expf(-x));
  } else {
    const float start = 0.3678794f; /* exp(-1): where the first phase ends */
    x -= 1.0f;
    const float ex = 1.0f - gm_expf(-x);
    return start + ex * (1.0f - start);
  }
}

#define SCRIPT__FAIL(msg)                         \
  do {                                            \
    snprintf(err, SCRIPT_ERROR_MAX, "%s", (msg)); \
    return 0;                                     \
  } while (0)
#define SCRIPT__REQ(n)                            \
  do {                                            \
    if (index < (n)) SCRIPT__FAIL("stack error"); \
  } while (0)
#define SCRIPT__ROOM(n)                                                 \
  do {                                                                  \
    if (index + (n) > SCRIPT_STACK_MAX) SCRIPT__FAIL("stack overflow"); \
  } while (0)
#define SCRIPT__OPS(n)                                                 \
  do {                                                                 \
    if ((size_t)(end - ptr) < (size_t)(n)) SCRIPT__FAIL("code error"); \
  } while (0)

static int script__exec(script_ctx *ctx, const uint32_t *code, uint32_t n_words, char *err)
{
  uint32_t *S = ctx->stack;
  int index = 0;
  const uint32_t *ptr = code, *end = code + n_words;
  int timeout = SCRIPT_STEPS_MAX;

  for (;;) {
    if (--timeout <= 0) SCRIPT__FAIL("endless loop (or at least a very long one)");
    if (ptr >= end) SCRIPT__FAIL("code error");
    const uint32_t cmd = *ptr++;
    const int count = (int)((cmd >> 16) & 0xffff);
    const int type = (int)((cmd >> 8) & 0xff);
    switch (cmd & 0xffff) {
    case SC_ADD | SC_INT:
      SCRIPT__REQ(count * 2);
      for (int i = 0; i < count; i++) S[index - count * 2 + i] = S[index - count * 2 + i] + S[index - count + i];
      index -= count;
      break;
    case SC_ADD | SC_FLOAT:
      SCRIPT__REQ(count * 2);
      for (int i = 0; i < count; i++) S[index - count * 2 + i] = script__w(script__f(S[index - count * 2 + i]) + script__f(S[index - count + i]));
      index -= count;
      break;
    case SC_SUB | SC_INT:
      SCRIPT__REQ(count * 2);
      for (int i = 0; i < count; i++) S[index - count * 2 + i] = S[index - count * 2 + i] - S[index - count + i];
      index -= count;
      break;
    case SC_SUB | SC_FLOAT:
      SCRIPT__REQ(count * 2);
      for (int i = 0; i < count; i++) S[index - count * 2 + i] = script__w(script__f(S[index - count * 2 + i]) - script__f(S[index - count + i]));
      index -= count;
      break;
    case SC_MUL | SC_INT:
      SCRIPT__REQ(count * 2);
      for (int i = 0; i < count; i++) S[index - count * 2 + i] = S[index - count * 2 + i] * S[index - count + i];
      index -= count;
      break;
    case SC_MUL | SC_FLOAT:
      SCRIPT__REQ(count * 2);
      for (int i = 0; i < count; i++) S[index - count * 2 + i] = script__w(script__f(S[index - count * 2 + i]) * script__f(S[index - count + i]));
      index -= count;
      break;
    case SC_DIV | SC_INT:
    case SC_MOD | SC_INT:
      SCRIPT__REQ(count * 2);
      for (int i = 0; i < count; i++) {
        const int32_t a = (int32_t)S[index - count * 2 + i], b = (int32_t)S[index - count + i];
        if (b == 0) SCRIPT__FAIL("division by zero");
        if (a == INT32_MIN && b == -1) SCRIPT__FAIL("integer overflow");
        S[index - count * 2 + i] = (uint32_t)((cmd & 0xff) == SC_DIV ? a / b : a % b);
      }
      index -= count;
      break;
    case SC_DIV | SC_FLOAT:
      SCRIPT__REQ(count * 2);
      for (int i = 0; i < count; i++) S[index - count * 2 + i] = script__w(script__f(S[index - count * 2 + i]) / script__f(S[index - count + i]));
      index -= count;
      break;
    case SC_MOD | SC_FLOAT:
      SCRIPT__REQ(count * 2);
      for (int i = 0; i < count; i++) S[index - count * 2 + i] = script__w(gm_modf(script__f(S[index - count * 2 + i]), script__f(S[index - count + i])));
      index -= count;
      break;
    case SC_SHIFTL | SC_INT:
    case SC_SHIFTR | SC_INT:
    case SC_ROLL | SC_INT:
    case SC_ROLR | SC_INT:
      SCRIPT__REQ(count * 2);
      for (int i = 0; i < count; i++) {
        const uint32_t a = S[index - count * 2 + i], b = S[index - count + i] & 31u;
        uint32_t r;
        switch (cmd & 0xff) {
        case SC_SHIFTL: r = a << b; break;
        case SC_SHIFTR: r = (uint32_t)((int32_t)a >> b); break;
        case SC_ROLL: r = (a << b) | (uint32_t)((int32_t)a >> ((32u - b) & 31u)); break; /* the original's >> is on a signed int */
        default: r = (uint32_t)((int32_t)a >> b) | (a << ((32u - b) & 31u)); break;
        }
        S[index - count * 2 + i] = r;
      }
      index -= count;
      break;
    case SC_DOT | SC_FLOAT: {
      SCRIPT__REQ(count * 2);
      float accu = 0;
      for (int i = 0; i < count; i++) accu += script__f(S[index - count * 2 + i]) * script__f(S[index - count + i]);
      index -= count * 2;
      S[index++] = script__w(accu);
      break;
    }
    case SC_NEG | SC_INT:
      SCRIPT__REQ(count);
      for (int i = 0; i < count; i++) S[index - count + i] = 0u - S[index - count + i];
      break;
    case SC_NEG | SC_FLOAT:
      SCRIPT__REQ(count);
      for (int i = 0; i < count; i++) S[index - count + i] = script__w(-script__f(S[index - count + i]));
      break;
    case SC_FTOI | SC_INT:
      SCRIPT__REQ(count);
      for (int i = 0; i < count; i++) S[index - count + i] = (uint32_t)sc__ftoi(script__f(S[index - count + i]));
      break;
    case SC_ITOF | SC_FLOAT:
      SCRIPT__REQ(count);
      for (int i = 0; i < count; i++) S[index - count + i] = script__w((float)(int32_t)S[index - count + i]);
      break;
    case SC_NOT | SC_INT:
      SCRIPT__REQ(1);
      S[index - 1] = !S[index - 1];
      break;
    case SC_NOTNOT | SC_INT:
      SCRIPT__REQ(1);
      S[index - 1] = !!S[index - 1];
      break;
    case SC_LOGAND | SC_INT:
      SCRIPT__REQ(2);
      S[index - 2] = S[index - 2] && S[index - 1];
      index--;
      break;
    case SC_LOGOR | SC_INT:
      SCRIPT__REQ(2);
      S[index - 2] = S[index - 2] || S[index - 1];
      index--;
      break;
    case SC_BINAND | SC_INT:
      SCRIPT__REQ(2);
      S[index - 2] = S[index - 2] & S[index - 1];
      index--;
      break;
    case SC_BINOR | SC_INT:
      SCRIPT__REQ(2);
      S[index - 2] = S[index - 2] | S[index - 1];
      index--;
      break;
    case SC_BINXOR | SC_INT:
      SCRIPT__REQ(2);
      S[index - 2] = S[index - 2] ^ S[index - 1];
      index--;
      break;

#define SCRIPT__CMP(NAME, OP)                                          \
  case NAME | SC_INT:                                                  \
    SCRIPT__REQ(2);                                                    \
    S[index - 2] = (int32_t)S[index - 2] OP(int32_t) S[index - 1];     \
    index--;                                                           \
    break;                                                             \
  case NAME | SC_FLOAT:                                                \
    SCRIPT__REQ(2);                                                    \
    S[index - 2] = script__f(S[index - 2]) OP script__f(S[index - 1]); \
    index--;                                                           \
    break;
      SCRIPT__CMP(SC_EQ, ==)
      SCRIPT__CMP(SC_NE, !=)
      SCRIPT__CMP(SC_GT, >)
      SCRIPT__CMP(SC_GE, >=)
      SCRIPT__CMP(SC_LT, <)
      SCRIPT__CMP(SC_LE, <=)
#undef SCRIPT__CMP

    case SC_B:
    case SC_BT:
    case SC_BF: {
      if ((cmd & 0xff) != SC_B) {
        SCRIPT__REQ(1);
        index--;
      }
      const int taken = (cmd & 0xff) == SC_B || ((cmd & 0xff) == SC_BT ? S[index] != 0 : S[index] == 0);
      if (taken) {
        const int64_t to = (int64_t)(ptr - code) + (int16_t)((cmd >> 16) & 0xffff);
        if (to < 0 || to > (int64_t)n_words) SCRIPT__FAIL("code error");
        ptr = code + to;
      }
      break;
    }
    case SC_STOP:
      if (index != 0) SCRIPT__FAIL("stack error");
      return 1;

    case SC_LITERAL | SC_INT:
    case SC_LITERAL | SC_FLOAT:
    case SC_LITERAL | SC_COLOR:
      SCRIPT__OPS(count);
      SCRIPT__ROOM(count);
      for (int i = 0; i < count; i++) S[index++] = *ptr++;
      break;

    case SC_MAKELOCAL | SC_INT:
    case SC_MAKELOCAL | SC_FLOAT:
    case SC_MAKELOCAL | SC_COLOR:
    case SC_MAKEGLOBAL | SC_INT:
    case SC_MAKEGLOBAL | SC_FLOAT:
    case SC_MAKEGLOBAL | SC_COLOR: {
      SCRIPT__OPS(1);
      const uint32_t si = *ptr++;
      if (si >= (uint32_t)ctx->n_symbols) SCRIPT__FAIL("code error");
      script_value *val = script_make_value(ctx, (script_type)type, count);
      if (!val) SCRIPT__FAIL("out of memory");
      if ((cmd & 0xff) == SC_MAKELOCAL)
        script_bind_local(ctx, ctx->symbols[si], val);
      else
        script_bind_global(ctx, ctx->symbols[si], val);
      break;
    }

    case SC_GETVARR | SC_INT:
    case SC_GETVARR | SC_FLOAT:
    case SC_GETVARR | SC_COLOR:
    case SC_GETVAR | SC_INT:
    case SC_GETVAR | SC_FLOAT:
    case SC_GETVAR | SC_COLOR:
    case SC_SETVARR | SC_INT:
    case SC_SETVARR | SC_FLOAT:
    case SC_SETVARR | SC_COLOR:
    case SC_SETVAR | SC_INT:
    case SC_SETVAR | SC_FLOAT:
    case SC_SETVAR | SC_COLOR:
    case SC_CLEARVARR | SC_INT:
    case SC_CLEARVARR | SC_FLOAT:
    case SC_CLEARVARR | SC_COLOR:
    case SC_CLEARVAR | SC_INT:
    case SC_CLEARVAR | SC_FLOAT:
    case SC_CLEARVAR | SC_COLOR: {
      const int kind = (int)(cmd & 0xff);
      const int ranged = kind == SC_GETVARR || kind == SC_SETVARR || kind == SC_CLEARVARR;
      int range0 = 0, range1 = count;
      SCRIPT__OPS(ranged ? 2 : 1);
      if (ranged) {
        const uint32_t cmd2 = *ptr++;
        range0 = (int)(cmd2 & 0xffff);
        range1 = (int)(cmd2 >> 16);
      }
      const uint32_t si = *ptr++;
      if (si >= (uint32_t)ctx->n_symbols) SCRIPT__FAIL("code error");
      script_value *val = ctx->symbols[si]->value;
      if (!val || !val->words || (range1 - range0) != count || val->type != type || range1 > val->count || range0 < 0) SCRIPT__FAIL("type error");
      if (kind == SC_GETVARR || kind == SC_GETVAR) {
        SCRIPT__ROOM(count);
        for (int i = range0; i < range1; i++) S[index++] = val->words[i];
      } else if (kind == SC_SETVARR || kind == SC_SETVAR) {
        SCRIPT__REQ(range1 - range0);
        index -= (range1 - range0);
        for (int i = range0; i < range1; i++) val->words[i] = S[index + i - range0];
      } else {
        for (int i = range0; i < range1; i++) val->words[i] = 0;
      }
      break;
    }

    case SC_SPLINE | SC_FLOAT: {
      SCRIPT__OPS(1);
      const uint32_t si = *ptr++;
      if (si >= (uint32_t)ctx->n_symbols) SCRIPT__FAIL("code error");
      script_value *val = ctx->symbols[si]->value;
      if (!val || !val->spline || val->count != count || val->type != 2) SCRIPT__FAIL("type error (spline)");
      SCRIPT__REQ(1);
      index--;
      float result[8];
      if (count > 8) SCRIPT__FAIL("type error (spline)");
      script_spline_eval(val->spline, script__f(S[index]), result, count);
      for (int i = 0; i < count; i++) S[index + i] = script__w(result[i]);
      index += count;
      break;
    }
    case SC_CAT | SC_INT:
    case SC_CAT | SC_FLOAT:
    case SC_CAT | SC_COLOR: break;

    case SC_INDEX | SC_INT:
    case SC_INDEX | SC_FLOAT:
    case SC_INDEX | SC_COLOR: {
      SCRIPT__REQ(1 + count);
      index--;
      const int32_t n = (int32_t)S[index];
      index -= count;
      if (n < 0 || n >= count) SCRIPT__FAIL("array out of bounds");
      S[index] = S[index + n];
      index++;
      break;
    }
    case SC_SPLICE | SC_INT:
    case SC_SPLICE | SC_FLOAT:
    case SC_SPLICE | SC_COLOR: {
      SCRIPT__OPS(1);
      const uint32_t cmd2 = *ptr++;
      const int range0 = (int)(cmd2 & 0xffff), range1 = (int)(cmd2 >> 16);
      SCRIPT__REQ(count);
      if (range0 < 0 || range1 > count || range1 < range0) SCRIPT__FAIL("array out of bounds");
      index -= count;
      const int old = index;
      for (int i = range0; i < range1; i++) S[index++] = S[old + i];
      break;
    }
    case SC_DUP | SC_INT:
    case SC_DUP | SC_FLOAT:
    case SC_DUP | SC_COLOR:
      SCRIPT__REQ(1);
      if (count < 1) SCRIPT__FAIL("code error");
      SCRIPT__ROOM(count - 1);
      for (int i = 1; i < count; i++) S[index + i - 1] = S[index - 1];
      index += count - 1;
      break;
    case SC_COND: {
      SCRIPT__REQ(1 + count * 2);
      index--;
      const uint32_t c = S[index];
      index -= count * 2;
      if (c == 0)
        for (int i = 0; i < count; i++) S[index + i] = S[index + i + count];
      index += count;
      break;
    }

    case SC_ABS | SC_FLOAT:
      SCRIPT__REQ(1);
      S[index - 1] = script__w(fabsf(script__f(S[index - 1])));
      break;
    case SC_SIGN | SC_FLOAT:
      SCRIPT__REQ(1);
      S[index - 1] = script__w(gm_signf(script__f(S[index - 1])));
      break;
    case SC_MAX | SC_FLOAT:
      SCRIPT__REQ(2);
      index--;
      S[index - 1] = script__w(gm_maxf(script__f(S[index - 1]), script__f(S[index])));
      break;
    case SC_MIN | SC_FLOAT:
      SCRIPT__REQ(2);
      index--;
      S[index - 1] = script__w(gm_minf(script__f(S[index - 1]), script__f(S[index])));
      break;
    case SC_SIN | SC_FLOAT:
      SCRIPT__REQ(1);
      S[index - 1] = script__w(gm_sinf(script__f(S[index - 1])));
      break;
    case SC_COS | SC_FLOAT:
      SCRIPT__REQ(1);
      S[index - 1] = script__w(gm_cosf(script__f(S[index - 1])));
      break;
    case SC_SIN1 | SC_FLOAT:
      SCRIPT__REQ(1);
      S[index - 1] = script__w(gm_sinf(script__f(S[index - 1]) * GM_PI2F));
      break;
    case SC_COS1 | SC_FLOAT:
      SCRIPT__REQ(1);
      S[index - 1] = script__w(gm_cosf(script__f(S[index - 1]) * GM_PI2F));
      break;
    case SC_TAN | SC_FLOAT:
      SCRIPT__REQ(1);
      S[index - 1] = script__w(gm_tanf(script__f(S[index - 1])));
      break;
    case SC_ATAN | SC_FLOAT:
      SCRIPT__REQ(1);
      S[index - 1] = script__w(gm_atanf(script__f(S[index - 1])));
      break;
    case SC_ATAN2 | SC_FLOAT:
      SCRIPT__REQ(2);
      index--;
      S[index - 1] = script__w(gm_atan2f(script__f(S[index - 1]), script__f(S[index])));
      break;
    case SC_SQRT | SC_FLOAT:
      SCRIPT__REQ(1);
      S[index - 1] = script__w(gm_sqrtf(script__f(S[index - 1])));
      break;
    case SC_POW | SC_FLOAT:
      SCRIPT__REQ(2);
      index--;
      S[index - 1] = script__w(gm_powf(script__f(S[index - 1]), script__f(S[index])));
      break;
    case SC_EXP | SC_FLOAT:
      SCRIPT__REQ(1);
      S[index - 1] = script__w(gm_expf(script__f(S[index - 1])));
      break;
    case SC_LOG | SC_FLOAT:
      SCRIPT__REQ(1);
      S[index - 1] = script__w(gm_logf(script__f(S[index - 1])));
      break;
    case SC_SMOOTHSTEP | SC_FLOAT:
      SCRIPT__REQ(1);
      S[index - 1] = script__w(gm_smoothstepf(script__f(S[index - 1])));
      break;
    case SC_RAMPUP | SC_FLOAT:
      SCRIPT__REQ(1);
      S[index - 1] = script__w(gm_absmodf(script__f(S[index - 1]), 1.0f) * 2 - 1);
      break;
    case SC_RAMPDOWN | SC_FLOAT:
      SCRIPT__REQ(1);
      S[index - 1] = script__w((1 - gm_absmodf(script__f(S[index - 1]), 1.0f)) * 2 - 1);
      break;
    case SC_TRIANGLE | SC_FLOAT: {
      SCRIPT__REQ(1);
      float f = gm_absmodf(script__f(S[index - 1]) + 0.25f, 1.0f) * 2;
      if (f > 1) f = 2 - f;
      S[index - 1] = script__w(f * 2 - 1);
      break;
    }
    case SC_PULSE | SC_FLOAT:
      SCRIPT__REQ(2);
      index--;
      S[index - 1] = script__w(gm_absmodf(script__f(S[index - 1]), 1.0f) > script__f(S[index]) ? 1.0f : -1.0f);
      break;
    case SC_EXPEASE | SC_FLOAT: {
      SCRIPT__REQ(2);
      index--;
      const float ratio = script__f(S[index]), f = script__f(S[index - 1]);
      if (f <= 0.0f)
        S[index - 1] = script__w(0.0f);
      else if (f >= 1.0f)
        S[index - 1] = script__w(1.0f);
      else
        S[index - 1] = script__w(script__exp_ease(f * ratio) / script__exp_ease(ratio));
      break;
    }
    case SC_FADEINOUT | SC_FLOAT: {
      SCRIPT__REQ(4);
      index -= 4;
      const float t = script__f(S[index + 0]), ti = script__f(S[index + 1]), to = script__f(S[index + 2]), s = script__f(S[index + 3]);
      float v = 0;
      const float t0 = ti - s, t1 = ti + s, t2 = to - s, t3 = to + s;
      if (t < t0)
        v = 0;
      else if (t < t1)
        v = gm_smoothstepf((t - t0) / (t1 - t0));
      else if (t < t2)
        v = 1;
      else if (t < t3)
        v = 1 - gm_smoothstepf((t - t2) / (t3 - t2));
      else
        v = 0;
      S[index++] = script__w(v);
      break;
    }
    case SC_NOISE | SC_FLOAT: {
      SCRIPT__REQ(1);
      index--;
      const uint32_t hash = gm_murmur(&S[index], 1); /* the hash of the float's bits, on purpose */
      const uint32_t mask = 0xffffffu;
      const float v = 2.0f * (float)(int32_t)(hash & mask) / (float)mask - 1.0f;
      S[index++] = script__w(v);
      break;
    }
    case SC_PERLINNOISE | SC_FLOAT: {
      SCRIPT__REQ(2);
      index -= 2;
      const int32_t time = sc__ftoi(script__f(S[index + 0]) * 65536.0f), curve = sc__ftoi(script__f(S[index + 1]) * 65536.0f);
      if (!ctx->perlin_ready) {
        gm_perlin_init(&ctx->perlin);
        ctx->perlin_ready = 1;
      }
      S[index++] = script__w(gm_perlin2d(&ctx->perlin, time, curve, 255, 0));
      break;
    }
    case SC_CLAMP | SC_FLOAT: {
      SCRIPT__REQ(2 + count);
      index -= 2;
      const float min = script__f(S[index]), max = script__f(S[index + 1]);
      for (int i = 0; i < count; i++) S[index - count + i] = script__w(gm_clampf(script__f(S[index - count + i]), min, max));
      break;
    }
    case SC_LENGTH | SC_FLOAT: {
      SCRIPT__REQ(count);
      index -= count;
      float accu = 0;
      for (int i = 0; i < count; i++) accu += script__f(S[index + i]) * script__f(S[index + i]);
      S[index++] = script__w(gm_sqrtf(accu));
      break;
    }
    case SC_NORMALIZE | SC_FLOAT: {
      SCRIPT__REQ(count);
      float accu = 0;
      for (int i = 0; i < count; i++) accu += script__f(S[index - count + i]) * script__f(S[index - count + i]);
      if (accu < 1e-20) {
        S[index - count] = script__w(1.0f);
        for (int i = 1; i < count; i++) S[index - count + i] = script__w(0.0f);
      } else {
        accu = gm_rsqrtf(accu);
        for (int i = 0; i < count; i++) S[index - count + i] = script__w(script__f(S[index - count + i]) * accu);
      }
      break;
    }
    case SC_MAP | SC_FLOAT: {
      SCRIPT__REQ(2 + count);
      index -= 2;
      const float min = script__f(S[index]), max = script__f(S[index + 1]);
      for (int i = 0; i < count; i++) {
        float f = (float)((double)script__f(S[index - count + i]) * 0.5 + 0.5); /* the original mixes float and double here */
        f = gm_clampf(f, 0, 1);
        S[index - count + i] = script__w(min + f * (max - min));
      }
      break;
    }
    case SC_FTOC | SC_COLOR: {
      SCRIPT__REQ(4);
      const float x = script__f(S[index - 4]), y = script__f(S[index - 3]), z = script__f(S[index - 2]), w = script__f(S[index - 1]);
      index -= 3;
      S[index - 1] = ((uint32_t)gm_clampi(sc__ftoi(x * 255 + 0.5f), 0, 255) << 16) | ((uint32_t)gm_clampi(sc__ftoi(y * 255 + 0.5f), 0, 255) << 8) |
                     ((uint32_t)gm_clampi(sc__ftoi(z * 255 + 0.5f), 0, 255)) | ((uint32_t)gm_clampi(sc__ftoi(w * 255 + 0.5f), 0, 255) << 24);
      break;
    }
    case SC_CTOF | SC_FLOAT: {
      SCRIPT__REQ(1);
      SCRIPT__ROOM(3);
      const uint32_t col = S[index - 1];
      index += 3;
      S[index - 4] = script__w((float)((col & 0x00ff0000u) >> 16) / 255.0f);
      S[index - 3] = script__w((float)((col & 0x0000ff00u) >> 8) / 255.0f);
      S[index - 2] = script__w((float)((col & 0x000000ffu)) / 255.0f);
      S[index - 1] = script__w((float)((col & 0xff000000u) >> 24) / 255.0f);
      break;
    }
    default: SCRIPT__FAIL("unknown opcode");
    }
  }
}

/* ---- ScriptCode ---- */

static int script__is_white(const char *s)
{
  if (!s) return 1;
  for (; *s; s++)
    if (!(*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t')) return 0;
  return 1;
}

SCRIPT_API script_code *script_code_new(const char *source)
{
  script_code *s = (script_code *)SCRIPT_MALLOC(sizeof *s);
  if (!s) return NULL;
  memset(s, 0, sizeof *s);
  const size_t n = strlen(source ? source : "");
  s->source = (char *)SCRIPT_MALLOC(n + 1);
  if (!s->source) {
    SCRIPT_FREE(s);
    return NULL;
  }
  memcpy(s->source, source ? source : "", n + 1);
  return s;
}

SCRIPT_API void script_code_free(script_code *s)
{
  if (!s) return;
  SCRIPT_FREE(s->code);
  SCRIPT_FREE(s->source);
  SCRIPT_FREE(s);
}

SCRIPT_API int script_code_execute(script_code *s, script_ctx *c)
{
  s->error[0] = 0;
  if (!s->code) {
    if (script__is_white(s->source)) return 1;
    s->code = sc__parse(c, s->source, &s->code_words, s->error);
    if (!s->code) {
      if (!s->error[0]) snprintf(s->error, sizeof s->error, "compile error");
      return 0;
    }
  }
  if (!script__exec(c, s->code, s->code_words, s->error)) {
    SCRIPT_FREE(s->code);
    s->code = NULL;
    s->code_words = 0;
    return 0;
  }
  return 1;
}

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif

#endif /* SCRIPT_IMPLEMENTATION_DONE */
#endif /* SCRIPT_IMPLEMENTATION */
