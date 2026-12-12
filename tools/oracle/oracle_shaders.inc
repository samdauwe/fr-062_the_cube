// oracle_shaders.inc - the -shaders mode of the oracle (included by oracle.cpp before oracle_frames.inc).
//
// While -frames replays the production's frames (hooks instead of drawing), every cluster that would be drawn asks the ORIGINAL ModMtrl for its shader
// (ModMtrl::FindShader -> CreateShader -> ShaderCreator, with the patches of make_frame_patches.py: the generated HLSL goes to ShaderDump* instead of D3DCompile).
// Output file (-shaders <file>), one block per distinct (material, CachedModInfo):
//
//   variant <n> mtrl=<page>@<x>,<y> target=<t> matrix=<m> env=<e> feat=<hex> ff=<hex> dir=<hex> point=<hex> spot=<hex> shadow=<hex> ord=<hex> rand=<hex> sinner=<hex> sfall=<hex>
//   state flags=<hex> blendc=<hex> blenda=<hex> atest=<hex> aref=<d> killl=<hex> kills=<hex> killf=<hex>
//   format <hex descriptors of the vertex format>
//   ps|vs hash=<fnv of the text> len=<bytes>                 then the text, every line prefixed with "> "
//   para <name> <type> <index> / bind <name> <type> <bind> <index> / input <name> <type> <index> / tex <slot> flags=<hex> <w>x<h> fmt=<hex>   (per stage, after its text)
//   end
//
// and one line per pass of every frame:   mpass <frame> <main|znormal|zonly> <drawn clusters> <hash>   (the hash is over (material, light env, mode, cluster, mesh))

#include <stdarg.h>
#include "wz4frlib/wz4_modmtrl.hpp"
#include "wz4frlib/wz4_modmtrlsc.hpp"

static FILE *gShOut = 0;
static sInt gShFrame = 0;
static FrameHash gShPass, gCPass;  // gCPass: the constants of the draws (cpass lines)

struct ShStage {
  char *text;
  sInt len;
  sInt type;
  sU32 hash;
  sInt npara, nbind, ninput, ntex;
  char lines[16384];
  sInt nlines;
};
static ShStage gShStage[2];
static sInt gShStages = 0;

static void sh_append(ShStage &s, const char *fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(s.lines + s.nlines, sizeof(s.lines) - s.nlines, fmt, ap);
  va_end(ap);
  if (n > 0) s.nlines += n;
}

static sU32 sh_fnv(const sChar *t)
{
  sU32 h = 2166136261u;
  for (sInt i = 0; t[i]; i++) {
    h ^= (sU32)(t[i] & 255);
    h *= 16777619u;
    if (t[i] > 255) {
      h ^= (sU32)(t[i] >> 8);
      h *= 16777619u;
    }
  }
  return h;
}

void ShaderDumpBegin(sInt shadertype, const sChar *text)
{
  ShStage &s = gShStage[gShStages];
  s.type = shadertype;
  s.nlines = 0;
  s.lines[0] = 0;
  s.npara = s.nbind = s.ninput = s.ntex = 0;
  s.len = strlen16(text);
  s.hash = sh_fnv(text);
  sh_append(s, "%s hash=%08x len=%d\n", shadertype == SCS_PS ? "ps" : "vs", s.hash, s.len);
  // the text, every line prefixed
  sInt i = 0;
  while (text[i]) {
    sh_append(s, "> ");
    while (text[i] && text[i] != '\n') {
      char c = (char)text[i];
      if (c == '\r') c = ' ';
      if (s.nlines < (sInt)sizeof(s.lines) - 2) s.lines[s.nlines++] = c;
      i++;
    }
    if (text[i] == '\n') i++;
    if (s.nlines < (sInt)sizeof(s.lines) - 2) s.lines[s.nlines++] = '\n';
    s.lines[s.nlines] = 0;
  }
}
static void sh_name(ShStage &s, const sChar *n)
{
  char b[128];
  sInt k = 0;
  for (; n[k] && k < 127; k++) b[k] = (char)n[k];
  b[k] = 0;
  sh_append(s, "%s", b);
}
void ShaderDumpPara(const sChar *name, sInt type, sInt index)
{
  ShStage &s = gShStage[gShStages];
  s.npara++;
  sh_append(s, "para ");
  sh_name(s, name);
  sh_append(s, " %d %d\n", type, index);
}
void ShaderDumpBind(const sChar *name, sInt type, sInt bind, sInt index)
{
  ShStage &s = gShStage[gShStages];
  s.nbind++;
  sh_append(s, "bind ");
  sh_name(s, name);
  sh_append(s, " %d %d %d\n", type, bind, index);
}
void ShaderDumpInput(const sChar *name, sInt type, sInt index)
{
  ShStage &s = gShStage[gShStages];
  s.ninput++;
  sh_append(s, "input ");
  sh_name(s, name);
  sh_append(s, " %d %d\n", type, index);
}
void ShaderDumpTex(sInt slot, sInt flags, Texture2D *tex)
{
  ShStage &s = gShStage[gShStages];
  s.ntex++;
  sInt w = 0, h = 0, fmt = 0;
  if (tex && tex->Texture) {
    w = tex->Texture->SizeX;
    h = tex->Texture->SizeY;
    fmt = tex->Texture->Flags & sTEX_FORMAT;
  }
  sh_append(s, "tex %d flags=%x %dx%d fmt=%x\n", slot, flags, w, h, fmt);
}
void ShaderDumpEnd() { gShStages++; }

struct ShVariant {
  ModMtrl *mtrl;
  CachedModInfo info;
};
static ShVariant gShVariants[1024];
static sInt gShVariantCount = 0;
static sInt gShDefaultDraws = 0, gShModDraws = 0, gShSkipped = 0;

static sU32 mtrl_identity(ModMtrl *m)
{
  sU32 h = 2166136261u;
  const sChar *n = (const sChar *)m->PageName;
  for (sInt i = 0; n[i]; i++) {
    h ^= (sU32)(n[i] & 255);
    h *= 16777619u;
  }
  h ^= (sU32)m->PageX;
  h *= 16777619u;
  h ^= (sU32)m->PageY;
  h *= 16777619u;
  return h;
}

static void sh_dump_variant(ModMtrl *m, const CachedModInfo &info, CachedModShader *cm)
{
  fprintf(gShOut, "variant %d mtrl=", gShVariantCount);
  {
    const sChar *n = (const sChar *)m->PageName;
    for (sInt i = 0; n[i]; i++) fputc((char)n[i], gShOut);
  }
  fprintf(gShOut, "@%d,%d target=%d matrix=%d env=%d feat=%x ff=%x dir=%x point=%x spot=%x shadow=%x ord=%x rand=%x sinner=%x sfall=%x\n", m->PageX, m->PageY,
          info.RenderTarget, info.MatrixMode, info.LightEnv, info.Features, info.FeatureFlags, info.DirLight, info.PointLight, info.SpotLight, info.Shadow,
          info.ShadowOrd, info.ShadowRand, info.SpotInner, info.SpotFalloff);
  fprintf(gShOut, "state flags=%x blendc=%x blenda=%x atest=%x aref=%d killl=%x kills=%x killf=%x\n", m->Flags, m->BlendColor, m->BlendAlpha, m->AlphaTest,
          m->AlphaRef, m->KillLight, m->KillShadow, m->KillFeatures);
  fprintf(gShOut, "format");
  if (cm->Format) {
    const sU32 *d = cm->Format->GetDesc();
    while (*d) fprintf(gShOut, " %x", *d++);
  }
  fprintf(gShOut, "\n");
  for (sInt i = 0; i < gShStages; i++) fputs(gShStage[i].lines, gShOut);
  fprintf(gShOut, "end\n");
}

// called for every cluster that a mesh draw would send to the GPU; returns the identity of its material (0 for a material that is not modular)
static sU32 const_hash(const sU32 *base, ModMtrlParaAssign &pa)
{
  // the floats the copy loop writes, in its order (what else is in a register of the constant buffer is left over from other shaders)
  sU32 h = 2166136261u;
  for (sInt i = 0; i < pa.CopyLoop.GetCount(); i++)
    for (sInt k = 0; k < pa.CopyLoop[i].Count; k++) {
      sU32 w = base[pa.CopyLoop[i].DestOffset + k];
      for (int b = 0; b < 4; b++) {
        h ^= (w >> (8 * b)) & 255;
        h *= 16777619u;
      }
    }
  return h;
}

static sU32 ShaderRecCluster(Wz4Mesh *m, sInt ci, sInt flags, sInt index, sInt *skip, const sMatrix34CM *mat)
{
  Wz4MeshCluster *cl = m->Clusters[ci];
  Wz4Mtrl *mt = cl->Mtrl ? cl->Mtrl : Wz4MeshType->DefaultMtrl;
  flags |= sRF_MATRIX_ONE;
  *skip = mt->SkipPhase(flags, index) ? 1 : 0;
  if (mt->Type != ModMtrlType) {
    if (!*skip) gShDefaultDraws++;
    return 0x1234abcdu;
  }
  ModMtrl *mm = (ModMtrl *)mt;
  sU32 id = mtrl_identity(mm);
  if (*skip)
    gShSkipped++;
  else
    gShModDraws++;
  if (*skip || mm->Error) return id;
  CachedModInfo info(flags, mm, index);
  sInt known = 0;
  for (sInt i = 0; i < gShVariantCount; i++)
    if (gShVariants[i].mtrl == mm && gShVariants[i].info == info) known = 1;
  if (!known) {
    if (gShVariantCount >= 1024) {
      printf("too many shader variants\n");
      _exit(3);
    }
    gShStages = 0;
    CachedModShader *cm = mm->FindShader(info);
    gShVariants[gShVariantCount].mtrl = mm;
    gShVariants[gShVariantCount].info = info;
    sh_dump_variant(mm, info, cm);
    gShVariantCount++;
  }
  // the constants ModMtrl::Set makes of the light environment (Calc ran when the pass began) and the model matrix
  {
    mm->Set(flags, index, mat, 0, 0, 0);
    CachedModShader *cm = mm->FindShader(info);
    ModLightEnv *env = ModMtrlType->LightEnv[index];
    sU32 ph = const_hash((const sU32 *)env->cbp.Data, cm->PSPara), vh = const_hash((const sU32 *)env->cbv.Data, cm->VSPara);
    sU32 mw[12];
    memcpy(mw, env->cbm.Data->m, sizeof mw);
    if (!mat) memset(mw, 0, sizeof mw);
    sU32 mh = 2166136261u;
    for (int i = 0; i < 12; i++)
      for (int b = 0; b < 4; b++) {
        mh ^= (mw[i] >> (8 * b)) & 255;
        mh *= 16777619u;
      }
    gCPass.Op();
    gCPass.W(id);
    gCPass.W(ph);
    gCPass.W(vh);
    gCPass.W(mh);
    if (gFrameVerbose) printf("  const %08x ps=%08x vs=%08x model=%08x\n", id, ph, vh, mh);
  }
  return id;
}

// The grid: every material the frames reached x target x features x directional x point light masks, one hash line each (not the text).
//   grid <mtrl> target=<t> feat=<f> dir=<d> point=<p> ps=<hash>:<len>:<paras>:<inputs>:<texs> vs=<hash>:<len>:<paras>:<binds>:<texs> format=<hex..> err=<0|1>
static void ShaderGrid()
{
  static ModMtrl *mt[64];
  sInt nm = 0;
  for (sInt i = 0; i < gShVariantCount && nm < 64; i++) {
    sInt k = 0;
    while (k < nm && mt[k] != gShVariants[i].mtrl) k++;
    if (k == nm) mt[nm++] = gShVariants[i].mtrl;
  }
  static const sInt targets[2] = { 1, 3 }, feats[4] = { 0, 1, 3, 7 }, dirs[3] = { 0, 2, 3 }, points[3] = { 0, 1, 3 };
  sInt lines = 0;
  for (sInt m = 0; m < nm; m++)
    for (sInt t = 0; t < 2; t++)
      for (sInt f = 0; f < 4; f++)
        for (sInt d = 0; d < 3; d++)
          for (sInt p = 0; p < 3; p++) {
            ModMtrl *mm = mt[m];
            CachedModInfo info;
            info.MatrixMode = sRF_MATRIX_ONE;
            info.RenderTarget = targets[t];
            info.LightEnv = 0;
            info.FeatureFlags = mm->FeatureFlags;
            info.Features = feats[f] & mm->KillFeatures;
            info.DirLight = dirs[d] & mm->KillLight;
            info.PointLight = points[p] & mm->KillLight;
            gShStages = 0;
            CachedModShader *cm = mm->FindShader(info);
            fprintf(gShOut, "grid ");
            {
              const sChar *n = (const sChar *)mm->PageName;
              for (sInt i = 0; n[i]; i++) fputc((char)n[i], gShOut);
            }
            fprintf(gShOut, "@%d,%d target=%d feat=%x dir=%x point=%x", mm->PageX, mm->PageY, info.RenderTarget, info.Features, info.DirLight, info.PointLight);
            if (gShStages == 2)
              fprintf(gShOut, " ps=%08x:%d:%d:%d:%d vs=%08x:%d:%d:%d:%d", gShStage[0].hash, gShStage[0].len, gShStage[0].npara, gShStage[0].ninput,
                      gShStage[0].ntex, gShStage[1].hash, gShStage[1].len, gShStage[1].npara, gShStage[1].nbind, gShStage[1].ntex);
            else
              fprintf(gShOut, " cached");
            fprintf(gShOut, " format");
            if (cm->Format) {
              const sU32 *dd = cm->Format->GetDesc();
              while (*dd) fprintf(gShOut, " %x", *dd++);
            }
            fprintf(gShOut, " err=%d\n", mm->Error ? 1 : 0);
            lines++;
          }
  fprintf(gShOut, "# %d grid lines over %d materials\n", lines, nm);
}
