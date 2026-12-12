/* anim.h - binds a node's animatable parameters for its script - single header, header-only (static inline)
 *
 * The original's generated Anim<Class> structs: Init() looks the symbols up once (sc->AddSymbol), Bind() makes each of them a local value
 * that points into the node's parameter words (BindLocalFloat/Int/Color). Here the same comes from the class table of wz4.h (the
 * `anim` entries tools/gen_classes.py generates from those structs): the symbol, its type, its element count and its first parameter word.
 *
 *   script_symbol *syms[WZ4_ANIM_MAX];
 *   anim_init(ctx, cls, syms);                     // once per node
 *   ... per frame, between script_begin and script_end:
 *   anim_bind(ctx, cls, syms, words);              // `words`: the node's working copy of its parameter words
 *   script_code_execute(code, ctx);
 *   script_flush_local(ctx);
 */
#ifndef ANIM_H_INCLUDED
#define ANIM_H_INCLUDED

#include <cube/core/script.h>
#include <cube/core/wz4.h>

#define WZ4_ANIM_MAX 160 /* the most any class binds: ModLight, 133 */

/* 0 when the class binds more than WZ4_ANIM_MAX (cannot happen with the generated tables) or a symbol cannot be made */
static inline int anim_init(script_ctx *ctx, const wz4_class_info *cls, script_symbol **syms)
{
  if (!cls || cls->n_anims > WZ4_ANIM_MAX) return 0;
  for (int i = 0; i < cls->n_anims; i++) {
    syms[i] = script_symbol_add(ctx, cls->anims[i].symbol);
    if (!syms[i]) return 0;
  }
  return 1;
}

static inline void anim_bind(script_ctx *ctx, const wz4_class_info *cls, script_symbol *const *syms, uint32_t *words)
{
  for (int i = 0; i < cls->n_anims; i++) {
    const wz4_anim_info *a = &cls->anims[i];
    const script_type t = a->kind == WZ4_ANIM_INT ? SCRIPT_INT : a->kind == WZ4_ANIM_FLOAT ? SCRIPT_FLOAT : SCRIPT_COLOR;
    script_bind_local_words(ctx, syms[i], t, a->count, &words[a->word]);
  }
}

#endif
