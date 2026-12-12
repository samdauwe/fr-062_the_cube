// The headless native oracle: drives the original werkkzeug4 code (see build_oracle.sh) and prints what it computes.
#include "base/types.hpp"
#include "base/system.hpp"
#include "wz4lib/doc.hpp"
#include "wz4frlib/wz4_mesh.hpp"
#include "wz4frlib/wz4_mesh_ops.hpp"
#include "wz4frlib/wz4_bsp_ops.hpp"
#include "wz4frlib/wz3_bitmap_code.hpp"
#include "gui/manager.hpp"
#include "util/taskscheduler.hpp"
#include "wz4lib/script.hpp"
#include "wz4frlib/wz4_demo2_ops.hpp"
#include "wz4frlib/wz4_demo2nodes.hpp"
#include "wz4frlib/wz4_modmtrl_ops.hpp"
#include "wz4frlib/wz4_ipp_ops.hpp"
#include "wz4frlib/fr062_ops.hpp"
#include "wz4frlib/wz4_ipp.hpp"
#include "wz4frlib/tron.hpp"
#include "wz4frlib/wz4_ipp_shader.hpp"
#include "wz4frlib/tron_shader.hpp"
const sGuiTheme sGuiThemeDefault = {};

void RegisterWZ4Classes()
{
  for (sInt i = 0; i < 2; i++) {
    sREGOPS(basic, 0);
    sREGOPS(poc, 1);
    sREGOPS(chaos_font, 0);
    sREGOPS(wz3_bitmap, 0);
    sREGOPS(wz4_anim, 0);
    sREGOPS(wz4_mtrl, 1);
    sREGOPS(chaosmesh, 1);
    sREGOPS(wz4_demo2, 0);
    sREGOPS(wz4_mesh, 0);
    sREGOPS(chaosfx, 0);
    sREGOPS(easter, 0);
    sREGOPS(wz4_bsp, 0);
    sREGOPS(wz4_mtrl2, 0);
    sREGOPS(tron, 1);
    sREGOPS(wz4_ipp, 0);
    sREGOPS(wz4_audio, 0);
    sREGOPS(fxparticle, 0);
    sREGOPS(wz4_modmtrl, 0);
    sREGOPS(wz4_modmtrlmod, 0);
    sREGOPS(fr062, 0);
  }
  Doc->FindType(L"Scene")->Secondary = 1;
  Doc->FindType(L"GenBitmap")->Order = 2;
  Doc->FindType(L"Wz4Mesh")->Order = 3;
  Doc->FindType(L"Wz4Render")->Order = 4;
  Doc->FindType(L"Wz4Mtrl")->Order = 5;
  // as wz4player/main.cpp: the conversion MakeTexture2 is tried first
  wClass *cl = Doc->FindClass(L"MakeTexture2", L"Texture2D");
  Doc->Classes.RemOrder(cl);
  Doc->Classes.AddHead(cl);
}
sINITMEM(0, 0);

#include <stdio.h>
#include <unistd.h>
#include <string.h>
static void out(const sChar *s)
{
  for (; *s; s++) putchar(*s < 128 ? *s : '?');
  fflush(stdout);
}
#define sDPrintF(...)       \
  do {                      \
    sString<1024> _b;       \
    _b.PrintF(__VA_ARGS__); \
    out(_b);                \
  } while (0)
static char perfdummy[1 << 16];

// ---- --dump: the facts the C99 loader (include/cube/core/wz4.h) must reproduce, one record per line ----
static void esc(const sChar *s, int len)  // UTF-8, with everything but [A-Za-z0-9._-] as %XX
{
  unsigned char buf[8];
  for (sInt i = 0; i < len; i++) {
    unsigned c = (unsigned short)s[i];
    if (c >= 0xd800 && c < 0xdc00 && i + 1 < len) {
      c = 0x10000 + ((c - 0xd800) << 10) + ((unsigned short)s[i + 1] - 0xdc00);
      i++;
    }
    int n = 0;
    if (c < 0x80)
      buf[n++] = c;
    else if (c < 0x800) {
      buf[n++] = 0xc0 | (c >> 6);
      buf[n++] = 0x80 | (c & 63);
    } else if (c < 0x10000) {
      buf[n++] = 0xe0 | (c >> 12);
      buf[n++] = 0x80 | ((c >> 6) & 63);
      buf[n++] = 0x80 | (c & 63);
    } else {
      buf[n++] = 0xf0 | (c >> 18);
      buf[n++] = 0x80 | ((c >> 12) & 63);
      buf[n++] = 0x80 | ((c >> 6) & 63);
      buf[n++] = 0x80 | (c & 63);
    }
    for (int k = 0; k < n; k++) {
      unsigned char b = buf[k];
      if ((b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || (b >= '0' && b <= '9') || b == '.' || b == '_' || b == '-')
        putchar(b);
      else
        printf("%%%02X", b);
    }
  }
}
static sU32 fnv(sU32 h, const void *p, int bytes)
{
  const unsigned char *c = (const unsigned char *)p;
  for (int i = 0; i < bytes; i++) {
    h ^= c[i];
    h *= 16777619u;
  }
  return h;
}
static sInt strlen16(const sChar *s)
{
  sInt n = 0;
  while (s[n]) n++;
  return n;
}

static void name16(const sChar *s) { esc(s, strlen16(s)); }

// the body of an op record: everything the loader reads from the file, as the original holds it after Init() + Serialize()
static void dump_body(wOp *op)
{
  wClass *cl = op->Class;
  printf(" class=");
  name16(cl->Name);
  printf(" type=");
  name16(cl->OutputType->Symbol);
  printf(" name=");
  name16(op->Name);
  printf(" pw=%d ps=%d ac=%d", cl->ParaWords, cl->ParaStrings, cl->ArrayCount);
  printf(" words=%08x", fnv(2166136261u, op->EditData, cl->ParaWords * 4));
  printf(" str=");
  for (sInt i = 0; i < op->EditStringCount; i++) {
    if (i) putchar('|');
    const sChar *t = op->EditString[i]->Get();
    esc(t, strlen16(t));
  }
  sU32 ah = 2166136261u;
  for (sInt i = 0; i < op->ArrayData.GetCount(); i++) ah = fnv(ah, op->ArrayData[i], cl->ArrayCount * 4);
  printf(" array=%d afnv=%08x", op->ArrayData.GetCount(), ah);
  printf(" script=");
  {
    const sChar *t = op->ScriptSource.Get();
    esc(t, strlen16(t));
  }
  printf(" sparas=%d", op->ScriptParas.GetCount());
  printf(" links=");
  for (sInt i = 0; i < op->Links.GetCount(); i++) {
    wOpInputInfo &l = op->Links[i];
    if (i) putchar(';');
    name16(l.LinkName);
    printf("/%d/", l.Select);
    if (l.Default) {
      name16(l.Default->Class->Name);
      putchar(':');
      name16(l.Default->Class->OutputType->Symbol);
    } else
      putchar('-');
  }
}

static int op_page(wOp *op)
{
  for (sInt p = 0; p < Doc->Pages.GetCount(); p++) {
    wPage *pg = Doc->Pages[p];
    for (sInt i = 0; i < pg->Ops.GetCount(); i++)
      if ((wOp *)pg->Ops[i] == op) return p * 100000 + i;
    for (sInt i = 0; i < pg->Tree.GetCount(); i++)
      if ((wOp *)pg->Tree[i] == op) return p * 100000 + 50000 + i;
  }
  return -1;
}
static void ref(wOp *op)
{
  int r = op_page(op);
  if (r < 0)
    putchar('-');
  else
    printf("%d.%d", r / 100000, r % 100000);
}

static void dump()
{
  // types and conversions, in the order the player registers them
  for (sInt i = 0; i < Doc->Types.GetCount(); i++) {
    printf("type ");
    name16(Doc->Types[i]->Symbol);
    printf(" parent=");
    if (Doc->Types[i]->Parent)
      name16(Doc->Types[i]->Parent->Symbol);
    else
      putchar('-');
    putchar('\n');
  }
  for (sInt i = 0; i < Doc->Conversions.GetCount(); i++) {
    wClass *c = Doc->Conversions[i];
    printf("conversion ");
    name16(c->Name);
    printf(" ");
    name16(c->Inputs[0].Type->Symbol);
    printf(" ");
    name16(c->OutputType->Symbol);
    putchar('\n');
  }
  for (sInt i = 0; i < Doc->Extractions.GetCount(); i++) {
    printf("extraction ");
    name16(Doc->Extractions[i]->Name);
    putchar('\n');
  }
  // what MakeConversionTo picks for every pair of types
  for (sInt a = 0; a < Doc->Types.GetCount(); a++)
    for (sInt b = 0; b < Doc->Types.GetCount(); b++) {
      wClass *found = 0;
      for (sInt k = 0; k < Doc->Conversions.GetCount(); k++)
        if (Doc->Conversions[k]->OutputType->IsType(Doc->Types[b]) && Doc->Types[a]->IsType(Doc->Conversions[k]->Inputs[0].Type)) {
          found = Doc->Conversions[k];
          break;
        }
      if (found) {
        printf("convert ");
        name16(Doc->Types[a]->Symbol);
        printf(" ");
        name16(Doc->Types[b]->Symbol);
        printf(" ");
        name16(found->Name);
        putchar('\n');
      }
    }
  // every class with its defaults (a fresh op after Init)
  for (sInt i = 0; i < Doc->Classes.GetCount(); i++) {
    wClass *cl = Doc->Classes[i];
    wOp *t = new wOp;
    t->Init(cl);
    printf("class ");
    name16(cl->Name);
    printf(" ");
    name16(cl->OutputType->Symbol);
    printf(" flags=%x pw=%d ps=%d ac=%d hw=%d extract=", cl->Flags, cl->ParaWords, cl->ParaStrings, cl->ArrayCount, cl->HelperWords);
    name16(cl->Extract);
    printf(" in=");
    for (sInt k = 0; k < cl->Inputs.GetCount(); k++) {
      if (k) putchar(',');
      name16(cl->Inputs[k].Type->Symbol);
      printf("/%x/", cl->Inputs[k].Flags);
      if (cl->Inputs[k].DefaultClass) {
        name16(cl->Inputs[k].DefaultClass->Name);
        putchar(':');
        name16(cl->Inputs[k].DefaultClass->OutputType->Symbol);
      } else
        putchar('-');
      putchar('/');
      name16(cl->Inputs[k].Name);
    }
    printf(" dw=");
    int first = 1;
    for (sInt k = 0; k < cl->ParaWords; k++) {
      sU32 v = ((sU32 *)t->EditData)[k];
      if (v) {
        printf("%s%d:%x", first ? "" : ",", k, v);
        first = 0;
      }
    }
    printf(" ds=");
    for (sInt k = 0; k < t->EditStringCount; k++) {
      const sChar *x = t->EditString[k]->Get();
      if (*x) {
        printf("%d:", k);
        esc(x, strlen16(x));
        putchar(',');
      }
    }
    printf(" select=");
    for (sInt k = 0; k < t->Links.GetCount(); k++) printf("%d", t->Links[k].Select);
    putchar('\n');
  }
  // the document options
  {
    wDocOptions &o = Doc->DocOptions;
    printf("options project=");
    name16(o.ProjectPath);
    printf(" name=");
    name16(o.ProjectName);
    printf(" quality=%d lod=%d bps=%d music=", o.TextureQuality, o.LevelOfDetail, o.BeatsPerSecond);
    name16(o.MusicFile);
    printf(" beatstart=%d beats=%d screen=%d,%d page=", o.BeatStart, o.Beats, o.ScreenX, o.ScreenY);
    name16(o.PageName);
    printf(" packfiles=");
    name16(o.Packfiles);
    printf(" hidden=%d bpm=%d samplerate=%d varbpm=%d dialog=%d ids=%d,%d\n", o.HiddenParts.GetCount(), o.BpmSegments.GetCount(), o.SampleRate, o.VariableBpm,
           o.DialogFlags, o.ProjectId, o.SiteId);
  }
  // pages and ops, in file order
  printf("pages %d\n", Doc->Pages.GetCount());
  for (sInt p = 0; p < Doc->Pages.GetCount(); p++) {
    wPage *pg = Doc->Pages[p];
    printf("page %d ", p);
    name16(pg->Name);
    printf(" tree=%d ops=%d treeops=%d\n", pg->IsTree, pg->Ops.GetCount(), pg->Tree.GetCount());
    for (sInt i = 0; i < pg->Ops.GetCount(); i++) {
      wStackOp *op = pg->Ops[i];
      printf("op %d.%d pos=%d,%d,%d,%d bypass=%d hide=%d", p, i, op->PosX, op->PosY, op->SizeX, op->SizeY, op->Bypass, op->Hide);
      dump_body(op);
      printf(" in=");
      for (sInt k = 0; k < op->Inputs.GetCount(); k++) {
        if (k) putchar(',');
        ref(op->Inputs[k]);
      }
      printf(" targets=");
      for (sInt k = 0; k < op->Links.GetCount(); k++) {
        if (k) putchar(',');
        if (op->Links[k].Link)
          ref(op->Links[k].Link);
        else
          putchar('-');
      }
      putchar('\n');
      for (sInt k = 0; k < op->Links.GetCount(); k++)
        if (op->Links[k].Default) {
          printf("default %d.%d.%d", p, i, k);
          dump_body(op->Links[k].Default);
          putchar('\n');
        }
    }
    for (sInt i = 0; i < pg->Tree.GetCount(); i++) {
      wTreeOp *op = pg->Tree[i];
      printf("treeop %d.%d level=%d flags=%d", p, i, op->TreeInfo.Level, op->TreeInfo.Flags);
      dump_body(op);
      putchar('\n');
    }
  }
  printf("stores %d\n", Doc->Stores.GetCount());
  for (sInt i = 0; i < Doc->Stores.GetCount(); i++) {
    printf("store ");
    name16(Doc->Stores[i]->Name);
    printf(" ");
    ref(Doc->Stores[i]);
    putchar('\n');
  }
  // the original's own reachability: wDocument::Connect ends with RootConnectR(FindStore("root")) which sets ConnectedToRoot
  int nroot = 0;
  for (sInt p = 0; p < Doc->Pages.GetCount(); p++)
    for (sInt i = 0; i < Doc->Pages[p]->Ops.GetCount(); i++)
      if (Doc->Pages[p]->Ops[i]->ConnectedToRoot) {
        printf("reach %d.%d\n", p, i);
        nroot++;
      }
  printf("reachcount %d\n", nroot);
  printf("allops %d unknown %d\n", Doc->AllOps.GetCount(), Doc->UnknownOps);
}


// ---- --script: what the original's script engine does with every script of the document ----------------------------------------------
// Each script is run through the original ScriptContext/ScriptCode with the real generated Anim.Bind of its class (the same calls
// RNxxx::Simulate makes), at a set of `time` values, and the parameter words it changed are printed (index:hex). The spline ops are built
// with the original RNSpline::Init and bound by name like RNSpline::Simulate does.
static ScriptContext *SC;
static sF32 SV[3];

static const sF32 script_times[] = { 0.0f,       1.0f / 16,  2.0f / 16,  3.0f / 16,  4.0f / 16,  5.0f / 16,  6.0f / 16, 7.0f / 16, 8.0f / 16, 9.0f / 16,
                                     10.0f / 16, 11.0f / 16, 12.0f / 16, 13.0f / 16, 14.0f / 16, 15.0f / 16, 1.0f,      0.37f,     1.1f,      -0.1f };

struct SplineBox {
  sPoolString name;
  ScriptSpline *spline;
  wOp *op;
};
static sArray<SplineBox> Splines;

static void build_splines()
{
  for (sInt p = 0; p < Doc->Pages.GetCount(); p++)
    for (sInt i = 0; i < Doc->Pages[p]->Ops.GetCount(); i++) {
      wOp *op = Doc->Pages[p]->Ops[i];
      if (sCmpString(op->Class->Name, L"Spline") != 0 || op->Class->OutputType != Wz4RenderType) continue;
      if (!op->ConnectedToRoot) continue;
      Wz4RenderParaSpline para;
      sCopyMem(&para, op->EditData, sizeof(para));
      sInt ac = op->ArrayData.GetCount();
      Wz4RenderArraySpline *ar = new Wz4RenderArraySpline[ac > 0 ? ac : 1];
      for (sInt k = 0; k < ac; k++) ar[k] = *(Wz4RenderArraySpline *)op->ArrayData[k];
      RNSpline *node = new RNSpline;
      node->Init(&para, ac, ar, op->EditString[0]->Get());
      SplineBox *b = Splines.AddMany(1);
      b->name = op->EditString[0]->Get();
      b->spline = node->Spline;
      b->op = op;
      delete[] ar;
    }
}

template <class Para, class Anim> static void run_script(wOp *op, sInt page, sInt idx)
{
  Para base;
  sCopyMem(&base, op->EditData, sizeof(base));
  if (sizeof(base) != op->Class->ParaWords * 4) {
    printf("script %d.%d SIZE MISMATCH %d vs %d\n", page, idx, (int)sizeof(base), op->Class->ParaWords * 4);
    return;
  }
  ScriptCode code(op->EditString[0]->Get());
  Anim anim;
  anim.Init(SC);
  for (sInt ti = 0; ti < (sInt)(sizeof(script_times) / sizeof(script_times[0])); ti++) {
    sF32 t = script_times[ti];
    Para para = base;
    SC->BeginExe();
    ScriptValue *vt = SC->MakeFloat(1), *vb = SC->MakeFloat(1), *vl = SC->MakeFloat(1), *vq = SC->MakeInt(1);
    vt->FloatPtr[0] = t;
    vb->FloatPtr[0] = t * 20;
    vl->FloatPtr[0] = t * 20;
    vq->IntPtr[0] = 0;
    SC->BindGlobal(SC->AddSymbol(L"time"), vt);
    SC->BindGlobal(SC->AddSymbol(L"basetime"), vb);
    SC->BindGlobal(SC->AddSymbol(L"localtime"), vl);
    SC->BindGlobal(SC->AddSymbol(L"lowquality"), vq);
    SC->PushGlobal();
    for (sInt k = 0; k < Splines.GetCount(); k++) SC->BindGlobal(SC->AddSymbol(Splines[k].name), SC->MakeValue(Splines[k].spline));
    anim.Bind(SC, &para);
    sBool ok = code.Execute(SC);
    SC->FlushLocal();
    SC->PopGlobal();
    SC->EndExe();
    printf("script %d.%d reach=%d t=%08x ok=%d", page, idx, op->ConnectedToRoot ? 1 : 0, *(sU32 *)&t, ok ? 1 : 0);
    if (!ok) {
      printf(" err=");
      esc(code.ErrorMsg, strlen16(code.ErrorMsg));
    }
    const sU32 *a = (const sU32 *)&base, *b = (const sU32 *)&para;
    printf(" changed=");
    int first = 1;
    for (sInt k = 0; k < op->Class->ParaWords; k++)
      if (a[k] != b[k]) {
        printf("%s%d:%08x", first ? "" : ",", k, b[k]);
        first = 0;
      }
    printf("\n");
  }
}

static void dump_scripts()
{
  build_splines();
  SC = new ScriptContext;
  for (sInt p = 0; p < Doc->Pages.GetCount(); p++)
    for (sInt i = 0; i < Doc->Pages[p]->Ops.GetCount(); i++) {
      wOp *op = Doc->Pages[p]->Ops[i];
      if (op->EditStringCount < 1 || op->Class->OutputType != Wz4RenderType) continue;
      const sChar *src = op->EditString[0]->Get();
      if (!*src) continue;
      const sChar *n = op->Class->Name;
      if (!sCmpString(n, L"ModSlice"))
        run_script<Wz4RenderParaModSlice, Wz4RenderAnimModSlice>(op, p, i);
      else if (!sCmpString(n, L"Transform"))
        run_script<Wz4RenderParaTransform, Wz4RenderAnimTransform>(op, p, i);
      else if (!sCmpString(n, L"Camera"))
        run_script<Wz4RenderParaCamera, Wz4RenderAnimCamera>(op, p, i);
      else if (!sCmpString(n, L"Layer2D"))
        run_script<Wz4RenderParaLayer2D, Wz4RenderAnimLayer2D>(op, p, i);
      else if (!sCmpString(n, L"ModMisc"))
        run_script<Wz4RenderParaModMisc, Wz4RenderAnimModMisc>(op, p, i);
      else if (!sCmpString(n, L"ModLight"))
        run_script<Wz4RenderParaModLight, Wz4RenderAnimModLight>(op, p, i);
      else if (!sCmpString(n, L"SSAO"))
        run_script<Wz4RenderParaSSAO, Wz4RenderAnimSSAO>(op, p, i);
    }
}

// ---- --math: the original's random generators and Perlin noise ---------------------------------------------------------------------
extern sF32 sPerlinRandom2D[256][2];
extern sInt sPerlinPermute[512];
// -floatfmt <file>: the original's "%f" (sFormatString, sFloatInfo) of every float whose bits (8 hex digits) a line of <file> holds: the text matgen.h must print
static void dump_floatfmt(const char *path)
{
  FILE *f = fopen(path, "rb");
  char line[64];
  while (f && fgets(line, 64, f)) {
    unsigned u;
    if (sscanf(line, "%x", &u) != 1) continue;
    sF32 v;
    memcpy(&v, &u, 4);
    sString<64> s;
    s.PrintF(L"%f", v);
    char b[64];
    int i = 0;
    for (; s[i] && i < 63; i++) b[i] = (char)s[i];
    b[i] = 0;
    printf("%08x %s\n", u, b);
  }
  if (f) fclose(f);
}

static void dump_math()
{
  static const sU32 seeds[] = { 0, 1, 7, 12345, 0xdeadbeef, 3932531296u /* 0-362436000: the y==0 branch of sRandomKISS */ };
  for (int si = 0; si < 6; si++) {
    sU32 seed = seeds[si];
    {
      sRandom r(seed);
      printf("random seed=%u:", seed);
      for (int i = 0; i < 16; i++) printf(" %08x", r.Int32());
      printf("\n");
    }
    {
      sRandom r(seed);
      printf("random16 seed=%u:", seed);
      for (int i = 0; i < 16; i++) printf(" %04x", r.Int16());
      printf("\n");
    }
    {
      sRandom r(seed);
      printf("randomint seed=%u:", seed);
      for (int i = 0; i < 16; i++) printf(" %d", r.Int(1 + i * 37));
      printf("\n");
    }
    {
      sRandom r(seed);
      printf("randomfloat seed=%u:", seed);
      for (int i = 0; i < 16; i++) {
        sF32 f = r.Float(3.5f);
        printf(" %08x", *(sU32 *)&f);
      }
      printf("\n");
    }
    {
      sRandomMT r(seed);
      printf("mt seed=%u:", seed);
      for (int i = 0; i < 16; i++) printf(" %08x", r.Int32());
      printf("\n");
    }
    {
      sRandomMT r(seed);
      sU32 h = 2166136261u;
      for (int i = 0; i < 2000; i++) {
        h ^= r.Int32();
        h *= 16777619u;
      }
      printf("mt2000 seed=%u: %08x\n", seed, h);
    }
    {
      sRandomMT r(seed);
      printf("mtint seed=%u:", seed);
      for (int i = 0; i < 16; i++) printf(" %d", r.Int(1 + i * 37));
      printf("\n");
    }
    {
      sRandomMT r(seed);
      printf("mtfloat seed=%u:", seed);
      for (int i = 0; i < 16; i++) {
        sF32 f = r.Float(3.5f);
        printf(" %08x", *(sU32 *)&f);
      }
      printf("\n");
    }
    {
      sRandomKISS r(seed);
      printf("kiss seed=%u:", seed);
      for (int i = 0; i < 16; i++) printf(" %08x", r.Int32());
      printf("\n");
    }
    {
      sRandomKISS r(seed);
      printf("kissfloat seed=%u:", seed);
      for (int i = 0; i < 16; i++) {
        sF32 f = r.Float(3.5f);
        printf(" %08x", *(sU32 *)&f);
      }
      printf("\n");
    }
  }
  sU32 m[] = { 0, 1, 5, 255, 256, 0x7fffffff, 0x80000000u, 0xffffffffu };
  printf("makemask:");
  for (int i = 0; i < 8; i++) printf(" %08x", sMakeMask(m[i]));
  printf("\n");
  sU32 w[] = { 0x3f800000u, 0x12345678u, 0, 0xffffffffu, 0xdeadbeefu };
  printf("murmur:");
  for (int n = 0; n <= 5; n++) printf(" %08x", sChecksumMurMur(w, n));
  printf("\n");
  sF32 sm[] = { -1.0f, 0.0f, 0.1f, 0.25f, 0.5f, 0.75f, 0.999f, 1.0f, 2.0f };
  printf("smoothstep:");
  for (int i = 0; i < 9; i++) {
    sF32 f = sSmoothStep(sm[i]);
    printf(" %08x", *(sU32 *)&f);
  }
  printf("\n");
  printf("absmod:");
  for (int i = 0; i < 9; i++) {
    sF32 f = sAbsMod(sm[i] * 7.3f, 1.0f);
    printf(" %08x", *(sU32 *)&f);
  }
  printf("\n");
  // perlin: the tables and a grid of values (16.16 coordinates)
  {
    sU32 h = 2166136261u;
    for (int i = 0; i < 512; i++) {
      h ^= (sU32)sPerlinPermute[i];
      h *= 16777619u;
    }
    printf("perlin-permute %08x\n", h);
    h = 2166136261u;
    for (int i = 0; i < 256; i++)
      for (int k = 0; k < 2; k++) {
        h ^= *(sU32 *)&sPerlinRandom2D[i][k];
        h *= 16777619u;
      }
    printf("perlin-random2d %08x\n", h);
  }
  for (int gi = 0; gi < 24; gi++) {
    sInt x = (gi * 0x13a57) & 0xfffff, y = (gi * 0x2b3c1 + 0x1111) & 0xfffff;
    sInt mask = 255, seed = gi & 3;
    sF32 f = sPerlin2D(x, y, mask, seed);
    printf("perlin2d %d %d %d %d: %08x\n", x, y, mask, seed, *(sU32 *)&f);
  }
  // splines: weights of the three bases
  for (int i = 0; i <= 8; i++) {
    sF32 x = i / 8.0f, c[4], d[4];
    sHermite(x, c[0], c[1], c[2], c[3]);
    sHermiteUniform(x, 0.7f, 1.3f, 0.9f, d[0], d[1], d[2], d[3]);
    sF32 e[4];
    sUniformBSpline(x, e[0], e[1], e[2], e[3]);
    printf("spline-weights x=%08x:", *(sU32 *)&x);
    for (int k = 0; k < 4; k++) printf(" %08x", *(sU32 *)&c[k]);
    for (int k = 0; k < 4; k++) printf(" %08x", *(sU32 *)&d[k]);
    for (int k = 0; k < 4; k++) printf(" %08x", *(sU32 *)&e[k]);
    printf("\n");
  }
}

// ---- --scriptcases <file>: synthetic scripts through the original ScriptContext -------------------------------------------------------
// The file holds scripts separated by lines that start with "@@". Each runs against three valuations of the same locals (x,y float;
// v float[3]; w float[4]; n int; m int[2]; col colour) with `time` bound as a global; the output is "ok" and the final words of every variable.
struct CaseVars {
  sF32 x, y, v[3], w[4];
  sInt n, m[2];
  sU32 col;
};
static const CaseVars case_sets[3] = { { 0.25f, -1.5f, { 1, 2, 3 }, { 0.1f, 0.2f, 0.3f, 0.4f }, 7, { 3, -5 }, 0x80ff8040u },
                                       { 2.0f, 0.5f, { -1, 0, 4 }, { 0, 0, 0, 1 }, -3, { 0, 100 }, 0xffffffffu },
                                       { 0, 0, { 0, 0, 0 }, { 0, 0, 0, 0 }, 0, { 0, 0 }, 0 } };

static void run_case(const sChar *src, int idx)
{
  ScriptContext ctx;
  for (int set = 0; set < 3; set++) {
    CaseVars cv = case_sets[set];
    sF32 timev = 0.375f;
    ScriptCode code(src);
    ctx.BeginExe();
    ScriptValue *vt = ctx.MakeFloat(1);
    vt->FloatPtr[0] = timev;
    ctx.BindGlobal(ctx.AddSymbol(L"time"), vt);
    ctx.BindLocalFloat(ctx.AddSymbol(L"x"), 1, &cv.x);
    ctx.BindLocalFloat(ctx.AddSymbol(L"y"), 1, &cv.y);
    ctx.BindLocalFloat(ctx.AddSymbol(L"v"), 3, cv.v);
    ctx.BindLocalFloat(ctx.AddSymbol(L"w"), 4, cv.w);
    ctx.BindLocalInt(ctx.AddSymbol(L"n"), 1, &cv.n);
    ctx.BindLocalInt(ctx.AddSymbol(L"m"), 2, cv.m);
    ctx.BindLocalColor(ctx.AddSymbol(L"col"), &cv.col);
    sBool ok = code.Execute(&ctx);
    ctx.FlushLocal();
    ctx.EndExe();
    printf("case %d set %d ok=%d", idx, set, ok ? 1 : 0);
    if (ok) {
      const sU32 *p = (const sU32 *)&cv;
      printf(" x=%08x y=%08x v=%08x,%08x,%08x w=%08x,%08x,%08x,%08x n=%08x m=%08x,%08x col=%08x", p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8], p[9],
             p[10], p[11], p[12]);
    }
    printf("\n");
    fflush(stdout);  // the original calls sFatal on some scripts: keep everything printed before it
  }
}

static void dump_script_cases(const char *path)
{
  FILE *f = fopen(path, "rb");
  if (!f) {
    printf("cannot open %s\n", path);
    return;
  }
  static char buf[1 << 20];
  size_t n = fread(buf, 1, sizeof(buf) - 1, f);
  buf[n] = 0;
  fclose(f);
  static sChar wbuf[1 << 20];
  int idx = 0;
  char *s = buf;
  for (;;) {
    char *e = s;
    int last = 0;
    for (;;) {
      if (*e == 0) {
        last = 1;
        break;
      }
      if ((e == buf || e[-1] == '\n') && e[0] == '@' && e[1] == '@') break;
      e++;
    }
    size_t len = e - s;
    if (len > 0 || !last) {
      for (size_t i = 0; i < len; i++) wbuf[i] = (unsigned char)s[i];
      wbuf[len] = 0;
      run_case(wbuf, idx++);
    }
    if (last) break;
    while (*e && *e != '\n') e++;
    if (*e) e++;
    s = e;
  }
}

// ---- --bitmaps <dir with the .wz4tex files>: every reachable bitmap / texture op, executed by the original ----------------------------
static bool cls_is(wOp *op, const char *name)
{
  const sChar *n = op->Class->Name;
  int i = 0;
  for (; name[i]; i++)
    if (n[i] != (sChar)name[i]) return false;
  return n[i] == 0;
}
static bool type_is(wOp *op, const char *name)
{
  const sChar *n = op->Class->OutputType->Symbol;
  int i = 0;
  for (; name[i]; i++)
    if (n[i] != (sChar)name[i]) return false;
  return n[i] == 0;
}
static void print_result(wObject *obj)
{
  if (!obj) {
    printf(" result=none\n");
    return;
  }
  if (obj->Type == GenBitmapType) {
    GenBitmap *b = (GenBitmap *)obj;
    sU32 h = 2166136261u;
    const sU32 *p = (const sU32 *)b->Data;
    sInt n = b->XSize * b->YSize * 2;
    for (sInt k = 0; k < n; k++) {
      h ^= p[k];
      h *= 16777619u;
    }
    printf(" result=bitmap size=%dx%d fnv=%08x first=%016llx last=%016llx\n", b->XSize, b->YSize, h, (unsigned long long)b->Data[0],
           (unsigned long long)b->Data[b->Size - 1]);
  } else if (obj->Type == Texture2DType) {
    Texture2D *t = (Texture2D *)obj;
    sImageData *c = t->Cache;
    if (!c) {
      printf(" result=texture nocache\n");
      return;
    }
    printf(" result=texture format=%x size=%dx%d mips=%d bytes=%d fnv=%08x mipfnv=", c->Format, c->SizeX, c->SizeY, c->Mipmaps, c->GetByteSize(),
           fnv(2166136261u, c->Data, c->GetByteSize()));
    sInt off = 0, bpp = c->BitsPerPixel;
    for (sInt m = 0; m < c->Mipmaps; m++) {
      sInt sz = ((c->SizeX >> m) * (c->SizeY >> m) * bpp) / 8;
      printf("%s%08x", m ? "," : "", fnv(2166136261u, c->Data + off, sz));
      off += sz;
    }
    printf(" atlas=%d\n", t->Atlas.Entries.GetCount());
  } else
    printf(" result=object\n");
  fflush(stdout);
}
static bool op_on_page(wOp *op) { return op_page(op) >= 0; }
static void dump_conversions()
{
  // the conversion ops that the builder creates (kept in the Conversions list of the op that is converted)
  for (sInt p = 0; p < Doc->Pages.GetCount(); p++)
    for (sInt i = 0; i < Doc->Pages[p]->Ops.GetCount(); i++) {
      wStackOp *op = Doc->Pages[p]->Ops[i];
      for (sInt k = 0; k < op->Conversions.GetCount(); k++) {
        wOp *c = op->Conversions[k];
        printf("conversion src=%d.%d srcclass=", p, i);
        name16(op->Class->Name);
        printf(" srctype=");
        name16(op->Class->OutputType->Symbol);
        printf(" class=");
        name16(c->Class->Name);
        printf(" words=");
        for (sInt w = 0; w < c->Class->ParaWords; w++) printf("%s%08x", w ? "," : "", ((sU32 *)c->EditData)[w]);
        printf(" root=%d\n", op->ConnectedToRoot);
      }
    }
}
static void dump_conversion_results()
{
  // the MakeTexture2 conversions of reachable bitmaps, run the way the op does with default parameters (format 0).
  // The builder clears the Conversions lists when it runs, so the sources are collected first.
  wStackOp *src[256];
  int sp[256], si[256];
  int n = 0;
  for (sInt p = 0; p < Doc->Pages.GetCount(); p++)
    for (sInt i = 0; i < Doc->Pages[p]->Ops.GetCount(); i++) {
      wStackOp *op = Doc->Pages[p]->Ops[i];
      if (!op->ConnectedToRoot) continue;
      for (sInt k = 0; k < op->Conversions.GetCount(); k++)
        if (cls_is(op->Conversions[k], "MakeTexture2") && n < 256) {
          src[n] = op;
          sp[n] = p;
          si[n] = i;
          n++;
        }
    }
  for (int k = 0; k < n; k++) {
    printf("convresult src=%d.%d srcclass=", sp[k], si[k]);
    name16(src[k]->Class->Name);
    GenBitmap *g = (GenBitmap *)Doc->CalcOp(src[k]);
    sImage *img = new sImage;
    g->CopyTo(img);
    sInt format = Doc->DocOptions.TextureQuality > 0 ? (img->HasAlpha() ? sTEX_DXT5 : sTEX_DXT1) : sTEX_ARGB8888;
    Texture2D *t = new Texture2D;
    t->ConvertFrom(img, format | sTEX_2D);
    delete img;
    print_result(t);
    delete t;
  }
}
static void dump_bitmaps(const sChar *texdir)
{
  sCrtModel = 1;
  Doc->IsPlayer = sFALSE;
  dump_conversions();
  dump_conversion_results();  // keeps the converted texture data (Texture2D::Cache), which a player drops after uploading
  for (sInt p = 0; p < Doc->Pages.GetCount(); p++)
    for (sInt i = 0; i < Doc->Pages[p]->Ops.GetCount(); i++) {
      wStackOp *op = Doc->Pages[p]->Ops[i];
      if (!op->ConnectedToRoot) continue;
      const bool gen = type_is(op, "GenBitmap") && (cls_is(op, "Perlin") || cls_is(op, "Cell") || cls_is(op, "Flat") || cls_is(op, "Rotate"));
      const bool tex = type_is(op, "Texture2D") && (cls_is(op, "MakeTexture") || cls_is(op, "MakeTexture2") || cls_is(op, "Import"));
      if (!gen && !tex) continue;
      printf("bitmapop %d.%d class=", p, i);
      name16(op->Class->Name);
      printf(" words=");
      for (sInt k = 0; k < op->Class->ParaWords; k++) printf("%s%08x", k ? "," : "", ((sU32 *)op->EditData)[k]);
      if (cls_is(op, "Import")) {
        sString<512> orig = op->EditString[0]->Get();
        sInt n = strlen16(orig), b = n;
        while (b > 0 && orig[b - 1] != '/' && orig[b - 1] != '\\') b--;
        sString<512> path;
        path.PrintF(L"%s/%s", texdir, (const sChar *)orig + b);
        op->EditString[0]->Clear();
        op->EditString[0]->Print(path);
        printf(" file=");
        esc((const sChar *)orig + b, n - b);
      }
      printf(" inputs=");
      for (sInt k = 0; k < op->Inputs.GetCount(); k++) {
        if (k) putchar(',');
        ref(op->Inputs[k]);
      }
      fflush(stdout);
      sInt t0 = sGetTime();
      wObject *obj = Doc->CalcOp(op);
      sInt t1 = sGetTime();
      printf(" ms=%d", t1 - t0);
      print_result(obj);
    }
}

// ---- --meshes: every reachable Wz4Mesh / Wz4BSP operator, executed by the original --------------------------------------------------------
static sU32 hash_mesh_vertices(Wz4Mesh *m)
{
  sU32 h = 2166136261u;
  for (sInt i = 0; i < m->Vertices.GetCount(); i++) {
    const Wz4MeshVertex &v = m->Vertices[i];
    // the skin weights and indices are not hashed: the port keeps no skin data (the only producer is BSPToMesh, and Multiply drops its chunks)
    const sF32 f[] = { v.Pos.x,     v.Pos.y,  v.Pos.z, v.Normal.x, v.Normal.y, v.Normal.z, v.Tangent.x, v.Tangent.y,
                       v.Tangent.z, v.BiSign, v.U0,    v.V0,       v.U1,       v.V1,       v.Select };
    h = fnv(h, f, sizeof f);
  }
  return h;
}
static sU32 hash_mesh_faces(Wz4Mesh *m)
{
  sU32 h = 2166136261u;
  for (sInt i = 0; i < m->Faces.GetCount(); i++) {
    const Wz4MeshFace &f = m->Faces[i];
    sU32 w[8];
    w[0] = f.Cluster;
    w[1] = f.Count;
    w[2] = f.Select;
    w[3] = f.Selected;
    for (int k = 0; k < 4; k++) w[4 + k] = k < f.Count ? f.Vertex[k] : 0;
    h = fnv(h, w, sizeof w);
  }
  return h;
}
static void print_mesh_result(wObject *obj)
{
  if (!obj) {
    printf(" result=none\n");
    return;
  }
  if (obj->Type == Wz4MeshType) {
    Wz4Mesh *m = (Wz4Mesh *)obj;
    printf(" result=mesh faces=%d verts=%d clusters=%d vfnv=%08x ffnv=%08x cl=", m->Faces.GetCount(), m->Vertices.GetCount(), m->Clusters.GetCount(),
           hash_mesh_vertices(m), hash_mesh_faces(m));
    for (sInt c = 0; c < m->Clusters.GetCount(); c++) {
      sInt n = 0;
      for (sInt i = 0; i < m->Faces.GetCount(); i++)
        if (m->Faces[i].Cluster == c) n++;
      printf("%s%d", c ? "," : "", n);
    }
    printf("\n");
  } else
    printf(" result=object type=%s\n", "?");
  fflush(stdout);
}
static void dump_meshes()
{
  sCrtModel = 1;
  Doc->IsPlayer = sFALSE;
  for (sInt p = 0; p < Doc->Pages.GetCount(); p++)
    for (sInt i = 0; i < Doc->Pages[p]->Ops.GetCount(); i++) {
      wStackOp *op = Doc->Pages[p]->Ops[i];
      if (!op->ConnectedToRoot) continue;
      const bool mesh =
        type_is(op, "Wz4Mesh") && (cls_is(op, "Cube") || cls_is(op, "Grid") || cls_is(op, "Add") || cls_is(op, "Transform") || cls_is(op, "TransformEx") ||
                                   cls_is(op, "Invert") || cls_is(op, "Multiply") || cls_is(op, "SetMaterial") || cls_is(op, "BSPToMesh"));
      const bool bsp = type_is(op, "Wz4BSP");
      if (!mesh && !bsp) continue;
      printf("meshop %d.%d class=", p, i);
      name16(op->Class->Name);
      printf(" words=");
      for (sInt k = 0; k < op->Class->ParaWords; k++) printf("%s%08x", k ? "," : "", ((sU32 *)op->EditData)[k]);
      printf(" inputs=");
      for (sInt k = 0; k < op->Inputs.GetCount(); k++) {
        if (k) putchar(',');
        ref(op->Inputs[k]);
      }
      fflush(stdout);
      sInt t0 = sGetTime();
      wObject *obj = Doc->CalcOp(op);
      sInt t1 = sGetTime();
      printf(" ms=%d", t1 - t0);
      if (bsp)
        printf(" result=%s\n", obj ? "bsp" : "none");
      else
        print_mesh_result(obj);
    }
}

// ---- --bmpcases <file>: GenBitmap generators and texture conversions with synthetic parameters, called directly ---------------------------
// One line per step; floats are hex bit patterns, colours and integers are hex or decimal as scanf %i reads them.
//   perlin W H freq oct fadeoff seed mode amp gamma col0 col1
//   cell W H col0 col1 col2 max seed amp gamma mode mindist percent aspect
//   flat W H col
//   rotate W H cx cy angle sx sy tx ty border        (of the previous bitmap)
//   maketex FORMAT FLAGS                             (MakeTexture of the previous bitmap)
//   maketex2 FORMAT QUALITY                          (MakeTexture2 of the previous bitmap; QUALITY = the document's TextureQuality)
extern void xInitPerlin();
static sF32 hexf(unsigned u)
{
  sF32 f;
  *(unsigned *)&f = u;
  return f;
}
static void dump_bmp_cases(const char *path)
{
  sCrtModel = 1;
  Doc->IsPlayer = sFALSE;
  xInitPerlin();
  FILE *f = fopen(path, "rb");
  if (!f) {
    printf("cannot open %s\n", path);
    return;
  }
  char line[1024];
  int idx = 0;
  GenBitmap *cur = 0;
  while (fgets(line, sizeof line, f)) {
    if (line[0] == '#' || line[0] == '\n' || line[0] == 0) continue;
    char kind[32];
    int n = 0;
    if (sscanf(line, "%31s %n", kind, &n) < 1) continue;
    const char *a = line + n;
    printf("case %d %s", idx, kind);
    if (!strcmp(kind, "perlin")) {
      int w, h, freq, oct, seed, mode;
      unsigned fo, amp, gam, c0, c1;
      if (sscanf(a, "%i %i %i %i %x %i %i %x %x %x %x", &w, &h, &freq, &oct, &fo, &seed, &mode, &amp, &gam, &c0, &c1) != 11) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      delete cur;
      cur = new GenBitmap;
      cur->Init(w, h);
      cur->Perlin(freq, oct, hexf(fo), seed, mode, hexf(amp), hexf(gam), c0, c1);
      print_result(cur);
    } else if (!strcmp(kind, "cell")) {
      int w, h, max, seed, mode, percent;
      unsigned c0, c1, c2, amp, gam, md, asp;
      if (sscanf(a, "%i %i %x %x %x %i %i %x %x %i %x %i %x", &w, &h, &c0, &c1, &c2, &max, &seed, &amp, &gam, &mode, &md, &percent, &asp) != 13) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      delete cur;
      cur = new GenBitmap;
      cur->Init(w, h);
      cur->Cell(c0, c1, c2, max, seed, hexf(amp), hexf(gam), mode, hexf(md), percent, hexf(asp));
      print_result(cur);
    } else if (!strcmp(kind, "flat")) {
      int w, h;
      unsigned c;
      if (sscanf(a, "%i %i %x", &w, &h, &c) != 3) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      delete cur;
      cur = new GenBitmap;
      cur->Init(w, h);
      cur->Flat(c);
      print_result(cur);
    } else if (!strcmp(kind, "rotate") && cur) {
      int w, h, border;
      unsigned cx, cy, an, sx, sy, tx, ty;
      if (sscanf(a, "%i %i %x %x %x %x %x %x %x %i", &w, &h, &cx, &cy, &an, &sx, &sy, &tx, &ty, &border) != 10) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      GenBitmap *o = new GenBitmap;
      o->Init(w, h);
      o->Rotate(cur, hexf(cx), hexf(cy), hexf(an), hexf(sx), hexf(sy), hexf(tx), hexf(ty), border);
      delete cur;
      cur = o;
      print_result(cur);
    } else if (!strcmp(kind, "maketex") && cur) {
      int fmt, flags;
      if (sscanf(a, "%i %i", &fmt, &flags) != 2) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      static const sInt modes[] = { sTEX_ARGB8888, sTEX_A8, sTEX_I8, sTEX_DXT1, sTEX_DXT1A, sTEX_DXT3, sTEX_DXT5 };
      sInt fl = modes[fmt] | sTEX_2D;
      if (flags & 1) fl |= sTEX_NOMIPMAPS;
      Texture2D *t = new Texture2D;
      t->ConvertFrom((BitmapBase *)cur, fl);
      printf(" fmt=%d flags=%d", fmt, flags);
      print_result(t);
      delete t;
    } else if (!strcmp(kind, "maketex2") && cur) {
      int fmt, quality;
      if (sscanf(a, "%i %i", &fmt, &quality) != 2) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      Doc->DocOptions.TextureQuality = quality;
      static const sInt modes[] = { 0,         sTEX_ARGB8888, sTEX_A8,   sTEX_I8,   sTEX_DXT1,    sTEX_DXT1A,
                                    sTEX_DXT3, sTEX_DXT5,     sTEX_R16F, sTEX_R32F, sTEX_ARGB16F, sTEX_ARGB32F };
      sInt format = modes[fmt];
      Texture2D *out = new Texture2D;
      GenBitmap *in0 = cur;
      printf(" fmt=%d quality=%d", fmt, quality);
      switch (format) {
      case sTEX_R16F: {
        sImageData *id = new sImageData;
        id->Init2(format | sTEX_2D, 1, in0->XSize, in0->YSize, 1);
        sU64 *s = (sU64 *)in0->Data;
        sU16 *d = (sU16 *)id->Data;
        for (sInt i = 0; i < in0->XSize * in0->YSize; i++) {
          sU64 v = s[i];
          d[i] = sFloatToHalf(((v >> 32) & 0x7fff) / sF32(0x7fff));
        }
        out->ConvertFrom(id);
      } break;
      case sTEX_ARGB16F: {
        sImageData *id = new sImageData;
        id->Init2(format | sTEX_2D, 1, in0->XSize, in0->YSize, 1);
        sU64 *s = (sU64 *)in0->Data;
        sU16 *d = (sU16 *)id->Data;
        for (sInt i = 0; i < in0->XSize * in0->YSize; i++) {
          sU64 v = s[i];
          d[i * 4 + 0] = sFloatToHalf(((v >> 32) & 0x7fff) / sF32(0x7fff));
          d[i * 4 + 1] = sFloatToHalf(((v >> 8) & 0x7fff) / sF32(0x7fff));
          d[i * 4 + 2] = sFloatToHalf(((v >> 0) & 0x7fff) / sF32(0x7fff));
          d[i * 4 + 3] = sFloatToHalf(((v >> 48) & 0x7fff) / sF32(0x7fff));
        }
        out->ConvertFrom(id);
      } break;
      case sTEX_R32F: {
        sImageData *id = new sImageData;
        id->Init2(format | sTEX_2D, 1, in0->XSize, in0->YSize, 1);
        sU64 *s = (sU64 *)in0->Data;
        sF32 *d = (sF32 *)id->Data;
        for (sInt i = 0; i < in0->XSize * in0->YSize; i++) {
          sU64 v = s[i];
          d[i] = (((v >> 32) & 0x7fff) / sF32(0x7fff));
        }
        out->ConvertFrom(id);
      } break;
      case sTEX_ARGB32F: {
        sImageData *id = new sImageData;
        id->Init2(format | sTEX_2D, 1, in0->XSize, in0->YSize, 1);
        sU64 *s = (sU64 *)in0->Data;
        sF32 *d = (sF32 *)id->Data;
        for (sInt i = 0; i < in0->XSize * in0->YSize; i++) {
          sU64 v = s[i];
          d[i * 4 + 0] = (((v >> 32) & 0x7fff) / sF32(0x7fff));
          d[i * 4 + 1] = (((v >> 8) & 0x7fff) / sF32(0x7fff));
          d[i * 4 + 2] = (((v >> 0) & 0x7fff) / sF32(0x7fff));
          d[i * 4 + 3] = (((v >> 48) & 0x7fff) / sF32(0x7fff));
        }
        out->ConvertFrom(id);
      } break;
      default: {
        sImage *img = new sImage;
        in0->CopyTo(img);
        if (format == 0) {
          if (Doc->DocOptions.TextureQuality > 0)
            format = img->HasAlpha() ? sTEX_DXT5 : sTEX_DXT1;
          else
            format = sTEX_ARGB8888;
          if (Doc->DocOptions.TextureQuality > 1) {
            sImage *x = img->Half();
            delete img;
            img = x;
          }
        }
        out->ConvertFrom(img, format | sTEX_2D);
        delete img;
      }
      }
      print_result(out);
      delete out;
    } else
      printf(" unknown\n");
    idx++;
    fflush(stdout);
  }
  fclose(f);
}

// ---- --meshcases <file>: the mesh and BSP operators of the document, with synthetic parameters, run through their own generated code ------
// One line per step; floats are hex bit patterns, everything else decimal or hex as scanf %i reads it. The current mesh is "cur".
//   grid TX TZ SIDES SIZE | cube TX TY TZ SX SY SZ
//   selrand SEED                       vertex and face selections from a fixed generator (the C99 test uses the same)
//   transform SX SY SZ RX RY RZ TX TY TZ SEL | transformex SX SY SZ RX RY RZ TX TY TZ FLAGS SEL
//   invert SEL | multiply SX SY SZ RX RY RZ TX TY TZ COUNT FLAGS | setmat SEL CLUSTER MTRL (MTRL 0 = none, 1..3 = fake materials)
//   save N | load N | add N N...       (a copy in a slot / cur = a copy of the slot / cur = Add(slots...))
//   bspfrom THICKNESS | bslice MIN MAX PROB SEED MAXSPLITS | bsp2mesh EXPLODE
sBool Wz4MeshCmdGrid(wExecutive *, wCommand *);
sBool Wz4MeshCmdCube(wExecutive *, wCommand *);
sBool Wz4MeshCmdTransform(wExecutive *, wCommand *);
sBool Wz4MeshCmdTransformEx(wExecutive *, wCommand *);
sBool Wz4MeshCmdInvert(wExecutive *, wCommand *);
sBool Wz4MeshCmdMultiply(wExecutive *, wCommand *);
sBool Wz4MeshCmdSetMaterial(wExecutive *, wCommand *);
sBool Wz4MeshCmdAdd(wExecutive *, wCommand *);
sBool Wz4MeshCmdBSPToMesh(wExecutive *, wCommand *);
sBool Wz4BSPCmdFromMesh(wExecutive *, wCommand *);
sBool Wz4BSPCmdSliceAndDice(wExecutive *, wCommand *);
struct FakeMtrl : public Wz4Mtrl {
  void Prepare() {}
  sVertexFormatHandle *GetFormatHandle(sInt) { return 0; }
  void Set(sInt, sInt, const sMatrix34CM *, sInt, const sMatrix34CM *, sInt *) {}
  sBool SkipPhase(sInt, sInt) { return 0; }
};
static FakeMtrl *fake_mtrl[3];
static wObject *run_cmd(sBool (*fn)(wExecutive *, wCommand *), void *para, wObject **ins, sInt n, sBool &ok)
{
  wCommand cmd;
  cmd.Init();
  wCommand in[16];
  wCommand *ptr[16];
  for (sInt i = 0; i < n && i < 16; i++) {
    in[i].Init();
    in[i].Output = ins[i];
    ptr[i] = &in[i];
  }
  cmd.Data = (sU32 *)para;
  cmd.InputCount = n;
  cmd.FakeInputCount = n;
  cmd.Inputs = ptr;
  ok = fn(0, &cmd) && !cmd.ErrorFlag;
  return cmd.Output;
}
static void print_case_mesh(Wz4Mesh *m)
{
  printf(" result=mesh faces=%d verts=%d clusters=%d vfnv=%08x ffnv=%08x cl=", m->Faces.GetCount(), m->Vertices.GetCount(), m->Clusters.GetCount(),
         hash_mesh_vertices(m), hash_mesh_faces(m));
  for (sInt c = 0; c < m->Clusters.GetCount(); c++) {
    sInt n = 0;
    for (sInt i = 0; i < m->Faces.GetCount(); i++)
      if (m->Faces[i].Cluster == c) n++;
    printf("%s%d", c ? "," : "", n);
  }
  printf(" mt=");
  for (sInt c = 0; c < m->Clusters.GetCount(); c++) {
    sInt id = 0;
    for (int k = 0; k < 3; k++)
      if (m->Clusters[c]->Mtrl == fake_mtrl[k]) id = k + 1;
    printf("%s%d", c ? "," : "", id);
  }
  printf("\n");
}
static void dump_mesh_cases(const char *path)
{
  sCrtModel = 1;
  Doc->IsPlayer = sFALSE;
  for (int k = 0; k < 3; k++) fake_mtrl[k] = new FakeMtrl;
  FILE *f = fopen(path, "rb");
  if (!f) {
    printf("cannot open %s\n", path);
    return;
  }
  char line[1024];
  int idx = 0;
  Wz4Mesh *cur = 0, *slot[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
  Wz4BSP *bsp = 0;
  while (fgets(line, sizeof line, f)) {
    if (line[0] == '#' || line[0] == '\n' || line[0] == 0) continue;
    char kind[32];
    int n = 0;
    if (sscanf(line, "%31s %n", kind, &n) < 1) continue;
    const char *a = line + n;
    printf("case %d %s", idx, kind);
    sBool ok = sTRUE;
    wObject *res = 0;
    wObject *ins[16];
    unsigned u[9];
    int i1, i2;
    if (!strcmp(kind, "grid")) {
      unsigned sz;
      Wz4MeshParaGrid p;
      if (sscanf(a, "%i %i %i %x", &p.Tesselate[0], &p.Tesselate[1], &p.Sides, &sz) != 4) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      p.Size = hexf(sz);
      delete cur;
      cur = 0;
      cur = (Wz4Mesh *)run_cmd(Wz4MeshCmdGrid, &p, ins, 0, ok);
      if (ok)
        print_case_mesh(cur);
      else
        printf(" result=error\n");
    } else if (!strcmp(kind, "cube")) {
      Wz4MeshParaCube p;
      if (sscanf(a, "%i %i %i %x %x %x", &p.Tesselate[0], &p.Tesselate[1], &p.Tesselate[2], &u[0], &u[1], &u[2]) != 6) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      p.Scale.Init(hexf(u[0]), hexf(u[1]), hexf(u[2]));
      delete cur;
      cur = 0;
      cur = (Wz4Mesh *)run_cmd(Wz4MeshCmdCube, &p, ins, 0, ok);
      if (ok)
        print_case_mesh(cur);
      else
        printf(" result=error\n");
    } else if (!strcmp(kind, "selrand") && cur) {
      unsigned x;
      if (sscanf(a, "%i", &i1) != 1) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      x = (unsigned)i1;
      static const sF32 vs[5] = { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f };
      static const sU8 fs[4] = { 0, 1, 128, 255 };
      for (sInt i = 0; i < cur->Vertices.GetCount(); i++) {
        x = x * 1664525u + 1013904223u;
        cur->Vertices[i].Select = vs[(x >> 16) % 5];
      }
      for (sInt i = 0; i < cur->Faces.GetCount(); i++) {
        x = x * 1664525u + 1013904223u;
        cur->Faces[i].Select = fs[(x >> 16) % 4];
      }
      print_case_mesh(cur);
    } else if (!strcmp(kind, "transform") && cur) {
      Wz4MeshParaTransform p;
      if (sscanf(a, "%x %x %x %x %x %x %x %x %x %i", &u[0], &u[1], &u[2], &u[3], &u[4], &u[5], &u[6], &u[7], &u[8], &p.Selection) != 10) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      p.Scale.Init(hexf(u[0]), hexf(u[1]), hexf(u[2]));
      p.Rot.Init(hexf(u[3]), hexf(u[4]), hexf(u[5]));
      p.Trans.Init(hexf(u[6]), hexf(u[7]), hexf(u[8]));
      ins[0] = cur;
      res = run_cmd(Wz4MeshCmdTransform, &p, ins, 1, ok);
      delete cur;
      cur = (Wz4Mesh *)res;
      if (ok)
        print_case_mesh(cur);
      else
        printf(" result=error\n");
    } else if (!strcmp(kind, "transformex") && cur) {
      Wz4MeshParaTransformEx p;
      if (sscanf(a, "%x %x %x %x %x %x %x %x %x %i %i", &u[0], &u[1], &u[2], &u[3], &u[4], &u[5], &u[6], &u[7], &u[8], &p.Flags, &p.Selection) != 11) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      p.Scale.Init(hexf(u[0]), hexf(u[1]), hexf(u[2]));
      p.Rot.Init(hexf(u[3]), hexf(u[4]), hexf(u[5]));
      p.Trans.Init(hexf(u[6]), hexf(u[7]), hexf(u[8]));
      ins[0] = cur;
      res = run_cmd(Wz4MeshCmdTransformEx, &p, ins, 1, ok);
      delete cur;
      cur = (Wz4Mesh *)res;
      if (ok)
        print_case_mesh(cur);
      else
        printf(" result=error\n");
    } else if (!strcmp(kind, "invert") && cur) {
      Wz4MeshParaInvert p;
      if (sscanf(a, "%i", &p.Selection) != 1) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      ins[0] = cur;
      res = run_cmd(Wz4MeshCmdInvert, &p, ins, 1, ok);
      delete cur;
      cur = (Wz4Mesh *)res;
      if (ok)
        print_case_mesh(cur);
      else
        printf(" result=error\n");
    } else if (!strcmp(kind, "multiply") && cur) {
      Wz4MeshParaMultiply p;
      if (sscanf(a, "%x %x %x %x %x %x %x %x %x %i %i", &u[0], &u[1], &u[2], &u[3], &u[4], &u[5], &u[6], &u[7], &u[8], &p.Count, &p.Flags) != 11) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      p.Scale.Init(hexf(u[0]), hexf(u[1]), hexf(u[2]));
      p.Rot.Init(hexf(u[3]), hexf(u[4]), hexf(u[5]));
      p.Trans.Init(hexf(u[6]), hexf(u[7]), hexf(u[8]));
      ins[0] = cur;
      res = run_cmd(Wz4MeshCmdMultiply, &p, ins, 1, ok);
      delete cur;
      cur = (Wz4Mesh *)res;
      if (ok)
        print_case_mesh(cur);
      else
        printf(" result=error\n");
    } else if (!strcmp(kind, "setmat") && cur) {
      Wz4MeshParaSetMaterial p;
      int mt;
      if (sscanf(a, "%i %i %i", &p.Selection, &p.Cluster, &mt) != 3 || mt < 1 || mt > 3) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      ins[0] = cur;
      ins[1] = fake_mtrl[mt - 1];
      res = run_cmd(Wz4MeshCmdSetMaterial, &p, ins, 2, ok);
      delete cur;
      cur = (Wz4Mesh *)res;
      if (ok)
        print_case_mesh(cur);
      else
        printf(" result=error\n");
    } else if (!strcmp(kind, "save") && cur) {
      if (sscanf(a, "%i", &i1) != 1 || i1 < 0 || i1 > 7) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      delete slot[i1];
      slot[i1] = new Wz4Mesh;
      slot[i1]->CopyFrom(cur);
      print_case_mesh(slot[i1]);
    } else if (!strcmp(kind, "load")) {
      if (sscanf(a, "%i", &i1) != 1 || i1 < 0 || i1 > 7 || !slot[i1]) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      delete cur;
      cur = new Wz4Mesh;
      cur->CopyFrom(slot[i1]);
      print_case_mesh(cur);
    } else if (!strcmp(kind, "add")) {
      sInt cnt = 0;
      const char *q = a;
      int v, m2;
      while (cnt < 16 && sscanf(q, "%i%n", &v, &m2) == 1) {
        ins[cnt++] = (v >= 0 && v < 8) ? (wObject *)slot[v] : 0;
        q += m2;
      }
      Wz4MeshParaAdd p;
      sClear(p);
      delete cur;
      cur = 0;
      cur = (Wz4Mesh *)run_cmd(Wz4MeshCmdAdd, &p, ins, cnt, ok);
      if (ok)
        print_case_mesh(cur);
      else
        printf(" result=error\n");
    } else if (!strcmp(kind, "bspfrom") && cur) {
      Wz4BSPParaFromMesh p;
      if (sscanf(a, "%i", &p.PlaneThickness) != 1) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      ins[0] = cur;
      delete bsp;
      bsp = 0;
      bsp = (Wz4BSP *)run_cmd(Wz4BSPCmdFromMesh, &p, ins, 1, ok);
      printf(" result=%s\n", ok ? "bsp" : "error");
      if (!ok) {
        delete bsp;
        bsp = 0;
      }
    } else if (!strcmp(kind, "bslice") && bsp) {
      Wz4BSPParaSliceAndDice p;
      unsigned mn, mx, pr;
      if (sscanf(a, "%x %x %x %i %i", &mn, &mx, &pr, &p.RandomSeed, &p.MaxSplits) != 5) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      p.MinSize = hexf(mn);
      p.MaxSize = hexf(mx);
      p.RandomPlanesAtMin = hexf(pr);
      ins[0] = bsp;
      Wz4BSP *o = (Wz4BSP *)run_cmd(Wz4BSPCmdSliceAndDice, &p, ins, 1, ok);
      delete bsp;
      bsp = o;
      printf(" result=%s\n", ok ? "bsp" : "error");
    } else if (!strcmp(kind, "bsp2mesh") && bsp) {
      Wz4MeshParaBSPToMesh p;
      unsigned ex;
      if (sscanf(a, "%x", &ex) != 1) {
        printf(" parse error\n");
        idx++;
        continue;
      }
      p.Explode = hexf(ex);
      ins[0] = bsp;
      delete cur;
      cur = 0;
      cur = (Wz4Mesh *)run_cmd(Wz4MeshCmdBSPToMesh, &p, ins, 1, ok);
      if (ok)
        print_case_mesh(cur);
      else
        printf(" result=error\n");
    } else
      printf(" unknown\n");
    (void)i2;
    idx++;
    fflush(stdout);
  }
  fclose(f);
}

#include "oracle_frames.inc"

void sMain()
{
  sSched = new sStsManager(128 * 1024, 512, 0);
  sSchedMon = (sStsPerfMon *)perfdummy;
  new wDocument;
  sAddRoot(Doc);
  Doc->IsPlayer = sTRUE;
  const sChar *file = sGetShellParameter(0, 0);
  sDPrintF(L"loading %s\n", file);
  if (!Doc->Load(file)) {
    sDPrintF(L"LOAD FAILED\n");
    sExit();
    return;
  }
  sDPrintF(L"loaded: %d ops, %d stores unknown=%d\n", Doc->AllOps.GetCount(), Doc->Stores.GetCount(), Doc->UnknownOps);
  if (!sGetShellSwitch(L"dump")) sCrtModel = 1;  // every mode but the document dump runs with the float functions of the Windows build
  if (sGetShellSwitch(L"dump")) {
    dump();
    sExit();
    return;
  }
  if (sGetShellSwitch(L"script")) {
    dump_scripts();
    fflush(stdout);
    _exit(0);
  }
  if (sGetShellSwitch(L"scriptcases")) {
    const sChar *cf = sGetShellParameter(L"scriptcases", 0);
    char cp[512];
    int i = 0;
    while (cf && cf[i] && i < 511) {
      cp[i] = (char)cf[i];
      i++;
    }
    cp[i] = 0;
    dump_script_cases(cp);
    fflush(stdout);
    _exit(0);
  }
  if (sGetShellSwitch(L"frames")) {
    const sChar *td = sGetShellParameter(L"frames", 0), *tf = sGetShellParameter(L"frametimes", 0);
    char tp[512];
    int i = 0;
    while (tf && tf[i] && i < 511) {
      tp[i] = (char)tf[i];
      i++;
    }
    tp[i] = 0;
    dump_frames(td, tp);
    fflush(stdout);
    _exit(0);
  }
  if (sGetShellSwitch(L"meshes")) {
    dump_meshes();
    fflush(stdout);
    _exit(0);
  }
  if (sGetShellSwitch(L"meshcases")) {
    const sChar *cf = sGetShellParameter(L"meshcases", 0);
    char cp[512];
    int i = 0;
    while (cf && cf[i] && i < 511) {
      cp[i] = (char)cf[i];
      i++;
    }
    cp[i] = 0;
    dump_mesh_cases(cp);
    fflush(stdout);
    _exit(0);
  }
  if (sGetShellSwitch(L"bitmaps")) {
    dump_bitmaps(sGetShellParameter(L"bitmaps", 0));
    fflush(stdout);
    _exit(0);
  }
  if (sGetShellSwitch(L"bmpcases")) {
    const sChar *cf = sGetShellParameter(L"bmpcases", 0);
    char cp[512];
    int i = 0;
    while (cf && cf[i] && i < 511) {
      cp[i] = (char)cf[i];
      i++;
    }
    cp[i] = 0;
    dump_bmp_cases(cp);
    fflush(stdout);
    _exit(0);
  }
  if (sGetShellSwitch(L"math")) {
    dump_math();
    fflush(stdout);
    _exit(0);
  }
  if (sGetShellSwitch(L"floatfmt")) {
    const sChar *cf = sGetShellParameter(L"floatfmt", 0);
    char cp[512];
    int i = 0;
    while (cf && cf[i] && i < 511) {
      cp[i] = (char)cf[i];
      i++;
    }
    cp[i] = 0;
    dump_floatfmt(cp);
    fflush(stdout);
    _exit(0);
  }
  const sChar *names[] = {
    L"sky", L"regulargrid", L"regulargridhalf", L"morphgrid_small", L"morphgrid", L"morphgrid2", L"splittercube", L"cell1bmp", L"cell1smallbmp", L"cell1", 0
  };
  for (sInt i = 0; names[i]; i++) {
    wOp *op = Doc->FindStore(names[i]);
    if (!op) {
      sDPrintF(L"no store %s\n", names[i]);
      continue;
    }
    sInt t0 = sGetTime();
    wObject *obj = Doc->CalcOp(op);
    sInt t1 = sGetTime();
    if (!obj) {
      sDPrintF(L"%s: CalcOp failed\n", names[i]);
      continue;
    }
    if (obj->Type == Wz4MeshType) {
      Wz4Mesh *m = (Wz4Mesh *)obj;
      sU32 h = 2166136261u;
      const sU32 *p = (const sU32 *)m->Vertices.GetData();
      sInt n = m->Vertices.GetCount() * sizeof(Wz4MeshVertex) / 4;
      for (sInt k = 0; k < n; k++) {
        h ^= p[k];
        h *= 16777619u;
      }
      sDPrintF(L"%s: mesh faces=%d verts=%d clusters=%d vertex-fnv=%08x  %dms\n", names[i], m->Faces.GetCount(), m->Vertices.GetCount(), m->Clusters.GetCount(),
               h, t1 - t0);
    } else if (obj->Type == GenBitmapType) {
      GenBitmap *b = (GenBitmap *)obj;
      sU32 h = 2166136261u;
      const sU32 *p = (const sU32 *)b->Data;
      sInt n = b->XSize * b->YSize * 2;
      for (sInt k = 0; k < n; k++) {
        h ^= p[k];
        h *= 16777619u;
      }
      sDPrintF(L"%s: bitmap %dx%d fnv=%08x %dms\n", names[i], b->XSize, b->YSize, h, t1 - t0);
    } else
      sDPrintF(L"%s: object of type %s %dms\n", names[i], obj->Type->Label, t1 - t0);
  }
  sExit();
}
