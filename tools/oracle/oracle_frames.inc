// oracle_frames.inc - the -frames mode of the oracle (included by oracle.cpp).
//
// Replays what wz4player does for one frame of the production (wz4frlib/wz4_demo2.cpp Wz4RenderType_::Show) on the ORIGINAL render nodes, with the recording
// hooks of tools/oracle/patches/{wz4_demo2,wz4_mesh,wz4_demo2nodes,wz4_ipp,tron}.cpp.diff in place of drawing, and prints what the original decided.
// Usage: oracle <doc.wz4> -frames <dir with the .wz4tex files> -frametimes <file: one TimeBeat per line> [-verbose]
//
// Output, per frame (lines that start with a letter are compared by tests/suites/frames.c, indented ones only appear with -verbose):
//
//   frame <index> tb=<TimeBeat, 16.16>
//   sim <n> <hash>                         the nodes whose script ran (SimulateCalc), in order
//   par <n> <hash>                         their evaluated parameters at the moment they simulate their children (SimulateChilds)
//   ctl <k> z=<0|1> clr=<hex> col=<hex> rf=<hex> view=<hash> env=<hash>      every RenderControl, in order, with the camera and the 16 light environments
//   mat <n> <hash>                         the model matrices every node got from Transform
//   prep <n> <hash>                        what Prepare did with meshes (BeforeFrame)
//   pass <main|znormal|zonly> <n> <hash>   the draw events of one pass: meshes (the clusters that survive the frustum), instances, Layer2D, effects
//   end <k>
//
// "hash" is FNV-1a over 32-bit words (the event, then its numbers), the same words tests/suites/frames.c writes. Floats are their bit patterns.
// clang-format off: the PARA/F/V3 macro lists read as tables and are not stable under the formatter

sInt gFrameRec = 0;
static sInt gFrameVerbose = 0;

struct FrameHash {
  sU32 h;
  sInt n;
  FrameHash() { Reset(); }
  void Reset()
  {
    h = 2166136261u;
    n = 0;
  }
  void W(sU32 w)
  {
    for (int i = 0; i < 4; i++) {
      h ^= (w >> (8 * i)) & 255;
      h *= 16777619u;
    }
  }
  void F(sF32 f)
  {
    sU32 u;
    memcpy(&u, &f, 4);
    W(u);
  }
  void Op() { n++; }
};

static FrameHash gSim, gPar, gMat, gPrep, gPass;
#include "oracle_shaders.inc"
static sInt gCtl = 0;
static const char *gPassName = "";
static const sU32 EV_DRAW = 1, EV_DRAWI = 2, EV_LAYERQUAD = 3, EV_LAYERDRAW = 4, EV_EFFECT = 5, EV_PREP = 6;

static sU32 hash_words(const sU32 *w, sInt n)
{
  sU32 h = 2166136261u;
  for (sInt i = 0; i < n; i++)
    for (int k = 0; k < 4; k++) {
      h ^= (w[i] >> (8 * k)) & 255;
      h *= 16777619u;
    }
  return h;
}
#include "oracle_ipp.inc"

// the identity of a node, as the document names it: "page.index" of its operator, "conv" for the operators the builder makes up (conversions)
static sU32 op_id_word(wOp *op)
{
  if (!op) return 0xffffffffu;
  int r = op_page(op);
  if (r < 0) return 0xfffffffeu;
  return (sU32)((r / 100000) * 100000 + (r % 100000));
}
static void op_id_text(wOp *op, char *buf)
{
  if (!op) {
    strcpy(buf, "-");
    return;
  }
  int r = op_page(op);
  if (r < 0)
    sprintf(buf, "conv:");
  else
    sprintf(buf, "%d.%d:", r / 100000, r % 100000);
  size_t n = strlen(buf);
  for (const sChar *c = op->Class->Name; *c && n < 60; c++) buf[n++] = (char)*c;
  buf[n] = 0;
}

// the evaluated parameters of the node classes the production reaches: the struct the node keeps as `Para`, hashed as words
static sBool node_para(Wz4RenderNode *n, const sU32 **words, sInt *count)
{
  wOp *op = n->Op;
  if (!op) return sFALSE;
#define PARA(cls, type)              \
  if (cls_is(op, cls)) {             \
    type *p = (type *)n;             \
    *words = (const sU32 *)&p->Para; \
    *count = sizeof(p->Para) / 4;    \
    return sTRUE;                    \
  }
  PARA("Camera", RNCamera)
  PARA("Clip", RNClip)
  PARA("Transform", RNTransform)
  PARA("Layer2D", RNLayer2D)
  PARA("ModLight", RNModLight) PARA("ModLightEnv", RNModLightEnv) PARA("ModMisc", RNModMisc) PARA("ModSlice", RNModSlice) PARA("SSAO", RNSSAO)
    PARA("DepthOfField2", RNDof2) PARA("Bloom", RNBloom)
#undef PARA
      if (op->Class->Name[0] == L'R' && cls_is(op, "RenderMesh"))
  {
    RNRenderMesh *p = (RNRenderMesh *)n;
    *words = (const sU32 *)&p->Para;
    *count = sizeof(p->Para) / 4;
    return sTRUE;
  }
  return sFALSE;
}

void FrameRecSimulateCalc(Wz4RenderNode *n)
{
  gSim.W(op_id_word(n->Op));
  gSim.Op();
  if (gFrameVerbose) {
    char b[80];
    op_id_text(n->Op, b);
    printf("  sim %s\n", b);
  }
}

void FrameRecSimulateChilds(Wz4RenderNode *n)
{
  const sU32 *w;
  sInt c;
  gPar.W(op_id_word(n->Op));
  gPar.Op();
  if (node_para(n, &w, &c)) {
    gPar.W(hash_words(w, c));
    gPar.W(c);
  } else
    gPar.W(0);
  if (gFrameVerbose) {
    char b[80];
    op_id_text(n->Op, b);
    printf("  par %s %08x\n", b, node_para(n, &w, &c) ? hash_words(w, c) : 0);
  }
}

// ---- light environments ----
static sInt env_words(ModLightEnv *e, sU32 *out)
{
  sInt n = 0;
#define F(x)                  \
  {                           \
    sF32 f = (x);             \
    memcpy(&out[n++], &f, 4); \
  }
#define V3(v) { F((v).x) F((v).y) F((v).z) }
#define V4(v) { F((v).x) F((v).y) F((v).z) F((v).w) }
#define I(x)              \
  {                       \
    out[n++] = (sU32)(x); \
  }
  F(e->FogAdd)
  F(e->FogMul)
  F(e->FogDensity)
  V3(e->FogColor)
  F(e->GroundFogAdd) F(e->GroundFogMul) F(e->GroundFogDensity) V3(e->GroundFogColor) V4(e->ws_GroundFogPlane) V4(e->Clip0) V4(e->Clip1) V4(e->Clip2)
    V4(e->Clip3) V3(e->Ambient) for (sInt i = 0; i < MM_MaxLight; i++)
  {
    ModLightEnv::Light &l = e->Lights[i];
    V3(l.ColFront)
    V3(l.ColMiddle)
    V3(l.ColBack)
    V3(l.ws_Pos)
    V3(l.ws_Dir) F(l.Range) F(l.Inner) F(l.Outer) F(l.Falloff) I(l.SM_Size) F(l.SM_BaseBias) F(l.SM_Filter) F(l.SM_SlopeBias) I(l.Mode) V3(l.ws_Pos_)
      V3(l.ws_Dir_)
  }
  V3(e->LimitShadowCenter)
  V3(e->LimitShadowRadius)
  I(e->Features)
  I(e->DirLight)
  I(e->PointLight) I(e->SpotLight) I(e->Shadow) I(e->ShadowOrd) I(e->ShadowRand) I(e->SpotInner) I(e->SpotFalloff) I(e->LimitShadow)
    I(e->LimitShadowFlags) for (sInt i = 0; i < 8; i++) V3(e->Color[i]) for (sInt i = 0; i < 8; i++) V4(e->Vector[i]) for (sInt i = 0; i < 4; i++)
  {
    const sU32 *m = (const sU32 *)&e->Matrix[i];
    for (sInt k = 0; k < (sInt)(sizeof(sMatrix34CM) / 4); k++) out[n++] = m[k];
  }
#undef F
#undef V3
#undef V4
#undef I
  return n;
}

static sU32 envs_hash()
{
  sU32 w[16 * 600];
  sInt n = 0;
  for (sInt i = 0; i < sMAX_LIGHTENV; i++) {
    sU32 tmp[800];
    sInt c = env_words(ModMtrlType->LightEnv[i], tmp);
    w[i] = hash_words(tmp, c);
    n++;
    if (gFrameVerbose) printf("  env %d %08x (%d words)\n", i, w[i], c);
  }
  return hash_words(w, n);
}

static sInt view_words(const sViewport &v, sU32 *w)
{
  sInt n = 0;
  const sU32 *m = (const sU32 *)&v.Camera;
  for (sInt k = 0; k < 12; k++) w[n++] = m[k];
  sF32 f[] = { v.ClipNear, v.ClipFar, v.ZoomX, v.ZoomY, v.CenterX, v.CenterY, v.TargetAspect, v.DepthOffset };
  memcpy(w + n, f, sizeof f);
  n += 8;
  w[n++] = v.Orthogonal;
  w[n++] = v.TargetSizeX;
  w[n++] = v.TargetSizeY;
  w[n++] = v.Target.x0;
  w[n++] = v.Target.y0;
  w[n++] = v.Target.x1;
  w[n++] = v.Target.y1;
  const sU32 *p = (const sU32 *)&v.ModelScreen;
  for (sInt k = 0; k < 16; k++) w[n++] = p[k];
  return n;
}

struct NodeList {
  Wz4RenderNode *n[8192];
  sInt count;
};
static void mark_nodes(Wz4RenderNode *n, sInt bit, sBool set, NodeList &order)
{
  if (set) {
    if (n->RecFlags & bit) return;
    n->RecFlags |= bit;
    if (order.count < 8192) order.n[order.count++] = n;
  } else
    n->RecFlags &= ~bit;
  for (sInt i = 0; i < n->Childs.GetCount(); i++) mark_nodes(n->Childs[i], bit, set, order);
}

static void print_tree(Wz4RenderNode *n, sInt depth)
{
  char b[80];
  op_id_text(n->Op, b);
  printf("  tree %*s%s rp=%d mc=%d childs=%d\n", depth * 2, "", b, n->Renderpass, n->MayCollapse, n->Childs.GetCount());
  if (depth < 40)
    for (sInt i = 0; i < n->Childs.GetCount(); i++) print_tree(n->Childs[i], depth + 1);
}

static void pass_begin(const char *name)
{
  gPassName = name;
  gPass.Reset();
  gShPass.Reset();
  gCPass.Reset();
  if (gFrameVerbose) printf("  pass %s\n", name);
}
static void pass_end()
{
  printf("pass %s %d %08x\n", gPassName, gPass.n, gPass.h);
  if (gShOut) {
    fprintf(gShOut, "mpass %d %s %d %08x\n", gShFrame, gPassName, gShPass.n, gShPass.h);
    fprintf(gShOut, "cpass %d %s %d %08x\n", gShFrame, gPassName, gCPass.n, gCPass.h);
  }
}

void FrameRecControl(Wz4RenderContext *ctx, Wz4RenderNode *root, sInt clrflg, sU32 clrcol, sInt zonly)
{
  sU32 w[64];
  sInt nw = view_words(ctx->View, w);
  printf("ctl %d z=%d clr=%x col=%08x rf=%x view=%08x env=%08x\n", gCtl, zonly, clrflg, clrcol, ctx->RenderFlags, hash_words(w, nw), envs_hash());
  if (gFrameVerbose) {
    printf("  cam");
    for (int k = 0; k < 12; k++) printf(" %08x", w[k]);
    printf("\n");
  }

  if (gFrameVerbose) print_tree(root, 0);
  if (gIppOut) ipp_control_begin(ctx, zonly);
  sMatrix34 mat;
  ctx->Root = root;
  root->ClearMatricesR();
  root->Transform(ctx, mat);
  ctx->Frustum.Init(ctx->View.ModelScreen);

  // the matrices every node got, in tree order (a node reached twice once)
  {
    static NodeList order;
    order.count = 0;
    mark_nodes(root, 0x40000000, sTRUE, order);
    FrameHash h;
    sInt count = 0;
    for (sInt i = 0; i < order.count; i++) {
      Wz4RenderNode *n = order.n[i];
      if (!n->Matrices.GetCount()) continue;
      h.W(op_id_word(n->Op));
      h.W(n->Matrices.GetCount());
      h.W(hash_words((const sU32 *)n->Matrices.GetData(), n->Matrices.GetCount() * sizeof(sMatrix34CM) / 4));
      count++;
      if (gFrameVerbose) {
        char b[80];
        op_id_text(n->Op, b);
        printf("  mat %s %d\n", b, n->Matrices.GetCount());
      }
    }
    mark_nodes(root, 0x40000000, sFALSE, order);
    printf("mat %d %08x\n", count, h.h);
  }

  gPrep.Reset();
  root->Prepare(ctx);
  ctx->NextRecMask();
  printf("prep %d %08x\n", gPrep.n, gPrep.h);

  if (zonly) {
    ctx->RenderMode = sRF_TARGET_ZONLY;
    ctx->PrepareView(ctx->View);
    pass_begin("zonly");
    root->Render(ctx);
    pass_end();
    ctx->NextRecMask();
  } else {
    if (ctx->RenderFlags & wRF_RenderZ) {
      ctx->RenderMode = sRF_TARGET_ZNORMAL;
      ctx->PrepareView(ctx->View);
      pass_begin("znormal");
      if (gIppOut) ipp_z_begin(ctx);
      root->Render(ctx);
      if (gIppOut) ipp_z_end(ctx);
      pass_end();
      ctx->NextRecMask();
    }
    if (ctx->RenderFlags & wRF_RenderMain) {
      ctx->RenderMode = sRF_TARGET_MAIN;
      ctx->PrepareView(ctx->View);
      pass_begin("main");
      root->Render(ctx);
      pass_end();
      ctx->NextRecMask();
    }
  }
  if (gIppOut) ipp_control_end(ctx);
  ctx->RenderMode = 0;
  ctx->Root = 0;
  printf("end %d\n", gCtl);
  gCtl++;
}

// ---- meshes ----
struct MeshId {
  Wz4Mesh *m;
  sU32 v, f;
  sU8 *ne;
};
static MeshId gMeshIds[512];
static sInt gMeshIdCount = 0;
static MeshId &mesh_id(Wz4Mesh *m)
{
  for (sInt i = 0; i < gMeshIdCount; i++)
    if (gMeshIds[i].m == m) return gMeshIds[i];
  if (gMeshIdCount >= 512) {
    printf("too many meshes\n");
    _exit(3);
  }
  MeshId &id = gMeshIds[gMeshIdCount++];
  id.m = m;
  id.v = hash_mesh_vertices(m);
  id.f = hash_mesh_faces(m);
  {
    sInt nc = m->Clusters.GetCount();
    id.ne = new sU8[nc > 0 ? nc : 1];
    for (sInt i = 0; i < nc; i++) id.ne[i] = 0;
    for (sInt i = 0; i < m->Faces.GetCount(); i++) id.ne[m->Faces[i].Cluster] = 1;
  }
  return id;
}

void FrameRecMesh(Wz4Mesh *m, sInt kind, sInt flags, sInt index, sInt mc, const sMatrix34CM *mats, const sFrustum *fr)
{
  MeshId &id = mesh_id(m);
  const sU32 *mw = (const sU32 *)mats;
  sInt mn = mats ? mc * (sInt)(sizeof(sMatrix34CM) / 4) : 0;
  if (kind == 0) {
    gPrep.W(EV_PREP);
    gPrep.W(id.v);
    gPrep.W(id.f);
    gPrep.W(index);
    gPrep.W(mc);
    gPrep.W(hash_words(mw, mn));
    gPrep.Op();
    if (gFrameVerbose) printf("  prep mesh=%08x/%08x env=%d n=%d\n", id.v, id.f, index, mc);
    return;
  }
  gPass.Op();
  gPass.W(kind == 1 ? EV_DRAW : EV_DRAWI);
  gPass.W(flags & sRF_TARGET_MASK);
  gPass.W(index);
  gPass.W(id.v);
  gPass.W(id.f);
  if (kind == 1) {
    sU32 vis = 0;
    sInt cl = m->Clusters.GetCount();
    sFrustum fri;
    fri.Transform(*fr, *mats);
    gPass.W(hash_words(mw, 12));
    gPass.W(cl);
    for (sInt i = 0; i < cl; i++) {
      sInt r = fri.IsInside(m->Clusters[i]->Bounds);
      gPass.W(r);
      if (r) vis++;
      if (r && gShOut && id.ne[i])  // a cluster without faces has no geometry and is not drawn
      {
        sInt skip = 0;
        sU32 mid = ShaderRecCluster(m, i, flags, index, &skip, mats);
        if (!skip) {
          gShPass.Op();
          gShPass.W(mid);
          gShPass.W(index);
          gShPass.W(flags & sRF_TARGET_MASK);
          gShPass.W(i);
          gShPass.W(id.v);
          gShPass.W(id.f);
        }
      }
    }
    if (gFrameVerbose) printf("  draw mode=%x env=%d mesh=%08x/%08x visible=%d/%d\n", flags & sRF_TARGET_MASK, index, id.v, id.f, vis, cl);
  } else {
    gPass.W(mc);
    gPass.W(hash_words(mw, mn));
    if (gFrameVerbose) printf("  drawi mode=%x env=%d mesh=%08x/%08x n=%d\n", flags & sRF_TARGET_MASK, index, id.v, id.f, mc);
  }
}

void FrameRecLayerQuad(Wz4RenderNode *n, const sF32 *q)
{
  // the quad is kept for the draw event that follows in the main pass (Prepare comes first)
  gPrep.W(EV_LAYERQUAD);
  gPrep.W(op_id_word(n->Op));
  gPrep.W(hash_words((const sU32 *)q, 16));
  gPrep.Op();
  if (gFrameVerbose) {
    char b[80];
    op_id_text(n->Op, b);
    printf("  layerquad %s x=%g..%g y=%g..%g\n", b, q[0], q[2], q[1], q[3]);
  }
}
void FrameRecLayerDraw(Wz4RenderNode *n, sInt mode)
{
  if (mode != sRF_TARGET_MAIN) return;
  gPass.Op();
  gPass.W(EV_LAYERDRAW);
  gPass.W(op_id_word(n->Op));
  if (gFrameVerbose) {
    char b[80];
    op_id_text(n->Op, b);
    printf("  layerdraw %s\n", b);
  }
}
void FrameRecEffect(Wz4RenderNode *n, Wz4RenderContext *ctx)
{
  const sU32 *w;
  sInt c;
  gPass.Op();
  gPass.W(EV_EFFECT);
  gPass.W(op_id_word(n->Op));
  if (node_para(n, &w, &c)) gPass.W(hash_words(w, c));
  if (gFrameVerbose) {
    char b[80];
    op_id_text(n->Op, b);
    printf("  effect %s\n", b);
  }
  if (gIppOut) {
    char b[80];
    op_id_text(n->Op, b);
    gIppNode = n;
    fprintf(gIppOut, "fx %s\n", b);
  }
}

// ---- the driver ----
static void redirect_imports(const sChar *texdir)
{
  for (sInt p = 0; p < Doc->Pages.GetCount(); p++)
    for (sInt i = 0; i < Doc->Pages[p]->Ops.GetCount(); i++) {
      wStackOp *op = Doc->Pages[p]->Ops[i];
      if (!cls_is(op, "Import") || !type_is(op, "Texture2D")) continue;
      sString<512> orig = op->EditString[0]->Get();
      sInt n = strlen16(orig), b = n;
      while (b > 0 && orig[b - 1] != '/' && orig[b - 1] != '\\') b--;
      sString<512> path;
      path.PrintF(L"%s/%s", texdir, (const sChar *)orig + b);
      op->EditString[0]->Clear();
      op->EditString[0]->Print(path);
    }
}

static void dump_frames(const sChar *texdir, const char *timesfile)
{
  sCrtModel = 1;
  Doc->IsPlayer = sFALSE;
  gFrameVerbose = sGetShellSwitch(L"verbose") ? 1 : 0;
  redirect_imports(texdir);
  wOp *rootop = Doc->FindStore(L"root");
  wObject *obj = rootop ? Doc->CalcOp(rootop) : 0;
  if (!obj || obj->Type != Wz4RenderType) {
    printf("root did not build: %s\n", obj ? "wrong type" : "null");
    return;
  }
  Wz4Render *ro = (Wz4Render *)obj;
  const sInt W = 1280, H = 720;
  {
    sScreenMode sm;
    sGetScreenMode(sm);
    sm.OverX = W;
    sm.OverY = H;
    sSetScreenMode(sm);
  }  // sViewport::SetTarget asks for the screen size
  sInt sx, sy;
  sGetScreenResolution(sx, sy);
  printf("screen %dx%d\n", sx, sy);

  FILE *f = fopen(timesfile, "rb");
  if (!f) {
    printf("cannot open %s\n", timesfile);
    return;
  }
  char line[256];
  sInt idx = 0;
  if (sGetShellSwitch(L"shaders")) {
    const sChar *sf = sGetShellParameter(L"shaders", 0);
    char sp[512];
    int k = 0;
    while (sf && sf[k] && k < 511) {
      sp[k] = (char)sf[k];
      k++;
    }
    sp[k] = 0;
    gShOut = fopen(sp, "wb");
  }
  if (sGetShellSwitch(L"ipp")) {
    const sChar *ip = sGetShellParameter(L"ipp", 0);
    char ipb[512];
    int k = 0;
    while (ip && ip[k] && k < 511) {
      ipb[k] = (char)ip[k];
      k++;
    }
    ipb[k] = 0;
    gIppOut = fopen(ipb, "wb");
    gIppRec = 1;
    gIppVerbose = gFrameVerbose;
    if (gIppOut)
      fprintf(gIppOut, "# Ground truth from the ORIGINAL post effects (tools/oracle -frames ... -ipp): what RNBloom/RNSSAO/RNDof2 ask the renderer to draw. "
                       "Format: tools/oracle/oracle_ipp.inc.\n");
  }
  gFrameRec = 1;
  while (fgets(line, sizeof line, f)) {
    if (line[0] == '#' || line[0] == '\n') continue;
    sInt tb = atoi(line);
    printf("frame %d tb=%d\n", idx, tb);
    if (gIppOut) fprintf(gIppOut, "frame %d tb=%d\n", idx, tb);
    gShFrame = idx;

    sRect screen;
    screen.Init(0, 0, W, H);
    sTargetSpec spec(screen);
    Wz4RenderContext ctx;
    ctx.Init(Wz4RenderType->Script, &spec, 0);
    ctx.IppHelper = Wz4RenderType->IppHelper;
    ctx.RenderFlags |= wRF_RenderMain;
    sViewport view;
    view.SetTarget(spec);
    view.Prepare();
    ctx.View = view;
    // wDocument::Show calls BeginShow of every type before the object is shown: ModMtrlType_::BeginShow resets the 16 light environments (Init)
    // and points light 0 against the camera of the player's default viewport. The fields Init() leaves alone (ws_Pos_, ws_Dir_, LimitShadow*) are
    // not set by anything but ModLight, and only read for headlights, which Init() switches off again: they are zeroed here, so that every frame
    // stands on its own and the port does not depend on the order of the frames.
    for (sInt i = 0; i < sMAX_LIGHTENV; i++) {
      ModLightEnv *e = ModMtrlType->LightEnv[i];
      e->Init();
      e->Lights[0].ws_Dir = -view.Camera.k;
      for (sInt l = 0; l < MM_MaxLight; l++) {
        e->Lights[l].ws_Pos_.Init(0, 0, 0);
        e->Lights[l].ws_Dir_.Init(0, 0, 0);
      }
      e->LimitShadowCenter.Init(0, 0, 0);
      e->LimitShadowRadius.Init(0, 0, 0);
    }
    ctx.ClearRecFlags(ro->RootNode);
    gSim.Reset();
    gPar.Reset();
    gCtl = 0;

    ScriptContext *Script = Wz4RenderType->Script;
    Script->BeginExe();
    ScriptValue *SV_Time = Script->MakeFloat(1);
    ScriptValue *SV_BaseTime = Script->MakeFloat(1);
    ScriptValue *SV_LocalTime = Script->MakeFloat(1);
    ScriptValue *SV_LowQuality = Script->MakeInt(1);
    SV_BaseTime->FloatPtr[0] = tb / 65536.0f;
    SV_Time->FloatPtr[0] = sFMod(tb / 65536.0f / 16, 1);
    SV_LocalTime->FloatPtr[0] = tb / 65536.0f;
    SV_LowQuality->IntPtr[0] = 0;
    Script->BindGlobal(Wz4RenderType->_Time, SV_Time);
    Script->BindGlobal(Wz4RenderType->_BaseTime, SV_BaseTime);
    Script->BindGlobal(Wz4RenderType->_LocalTime, SV_LocalTime);
    Script->BindGlobal(Wz4RenderType->_LowQuality, SV_LowQuality);
    ctx.SetCam = 0;
    ro->RootNode->Simulate(&ctx);
    Script->EndExe();
    if (ctx.CameraFlag == 0) {
      ctx.View = view;
      ctx.RenderControl(ro->RootNode, sCLEAR_ALL, 0xff000000, spec);
    }
    printf("sim %d %08x\n", gSim.n, gSim.h);
    printf("par %d %08x\n", gPar.n, gPar.h);
    printf("camflag %d setcam %d\n", ctx.CameraFlag, ctx.SetCam);
    fflush(stdout);
    idx++;
  }
  gFrameRec = 0;
  if (gIppOut) {
    fclose(gIppOut);
    gIppOut = 0;
  }
  fclose(f);
  if (gShOut) {
    fprintf(gShOut, "# %d shader variants; clusters drawn: %d with a modular material, %d with the default material, %d skipped by SkipPhase\n",
            gShVariantCount, gShModDraws, gShDefaultDraws, gShSkipped);
    gFrameRec = 1;
    ShaderGrid();
    gFrameRec = 0;
    fclose(gShOut);
  }
}
// clang-format on
