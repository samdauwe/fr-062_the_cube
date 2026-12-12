/* wz4_inputs.h - how an operator of the document finds its inputs and parameters (shared by the operator layers: bitmap_ops.h, mesh_ops.h)

   wBuilder::ParseR (wz4lib/build.cpp): for each input of the class, in order, a link's `select` says whether it takes the next stack input (0), the
   store the link names (1), nothing (2) or a specific stack input (3..); a default op fills an input that stays empty; a class with varargs takes
   all the stack inputs that are left, in order, after the declared ones.

   Header only (static inline), no state. LICENSE: BSD (the original code). */
#ifndef WZ4_INPUTS_H_INCLUDED
#define WZ4_INPUTS_H_INCLUDED

#include <string.h>

#include <cube/core/wz4.h>

/* fills in[0..*count) and returns 1; 0 when more than `max` inputs would come out. An input that is not connected is NULL. */
static inline int wz4_op_inputs(const wz4_op *op, const wz4_op **in, uint32_t max, uint32_t *count)
{
  uint32_t index = 0, n = 0;
  if (op->n_links > max) return 0;
  for (uint32_t k = 0; k < op->n_links; k++) {
    const wz4_link *l = &op->links[k];
    const wz4_op *x = NULL;
    switch (l->select) {
    case 0:
      if (index < op->n_inputs) x = op->inputs[index++];
      break;
    case 1: x = l->target; break;
    case 2: break;
    default:
      if (l->select >= 3 && (uint32_t)(l->select - 3) < op->n_inputs) x = op->inputs[l->select - 3];
      break;
    }
    if (!x && l->def) x = l->def;
    in[n++] = x;
  }
  if (op->cls && (op->cls->flags & WZ4_CF_VARARGS)) {
    while (index < op->n_inputs) {
      if (n >= max) return 0;
      in[n++] = op->inputs[index++];
    }
  }
  *count = n;
  return 1;
}

/* the index of the parameter word a field starts at; -1 when the class has no such field */
static inline int wz4_field_word(const wz4_class_info *cls, const char *field)
{
  for (int i = 0; i < cls->n_fields; i++)
    if (strcmp(cls->fields[i].name, field) == 0) return cls->fields[i].word;
  return -1;
}

#endif /* WZ4_INPUTS_H_INCLUDED */
