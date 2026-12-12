// oracle_ipp.inc - the -ipp mode of the oracle (included by oracle_frames.inc).
//
// The post effects of the production (Bloom, SSAO, DepthOfField2) run for real - RNBloom::Render, RNSSAO::Render, RNDof2::Render with IppHelper2's blur and
// the render target manager of util/ipp.cpp - on the renderer that draws nothing (graphics_blank.cpp). Three hooks (tools/oracle/make_frame_patches.py:
// graphics_blank.cpp, ipp.cpp) report what they are asked to do: the target they draw into, the material and its constants, the textures, the draw call.
// Usage: oracle <doc.wz4> -frames <dir> -frametimes <file> -ipp <output file>
//
// Output, per frame (compared by tests/suites/fx.c; floats are their bit patterns hashed, -verbose adds them):
//
//   frame <index> tb=<TimeBeat>
//   ctl <k> z=<0|1> screen=<WxH> ztarget=<WxH:fmt|-> zlow=<WxH:fmt|->
//   fx <op id> <class>
//   q <target WxH:fmt> <material>/<permutation> <texture WxH:fmt or -> ... ps=<floats>:<hash>
//   end <k>
//
// ztarget/zlow are written as the control made them (Wz4RenderContext::RenderControl). The materials are named by the object that owns them: IppHelper2's
// (copy, line9, rect16), the node's own (bloommask, bloomcomp, coc, dof2, ssao, ssaofin).

sInt gIppRec = 0;
static FILE *gIppOut = 0;
static sInt gIppVerbose = 0;
static Wz4RenderContext *gIppCtx = 0;
static Wz4RenderNode *gIppNode = 0;
static sTexture2D *gIppTarget = 0;
static sMaterial *gIppMtrl = 0;
static const sU32 *gIppPs = 0;
static sInt gIppPsCount = 0;

void IppRecTarget(sTexture2D *t) { gIppTarget = t; }

void IppRecSet(sMaterial *m, sCBufferBase **cb, sInt count)
{
  gIppMtrl = m;
  gIppPs = 0;
  gIppPsCount = 0;
  for (sInt i = 0; i < count; i++) {
    if (cb[i] && cb[i]->Slot >= sCBUFFER_PS && cb[i]->Slot < sCBUFFER_PS + sCBUFFER_MAXSLOT) {
      gIppPs = (const sU32 *)cb[i]->DataPersist;
      gIppPsCount = cb[i]->RegCount * 4;
    }
  }
}

static void ipp_tex(char *b, sTextureBase *t)
{
  if (!t) {
    strcpy(b, "-");
    return;
  }
  sTexture2D *t2 = (sTexture2D *)t;
  sprintf(b, "%dx%d:%d", t2->SizeX, t2->SizeY, t2->Flags & sTEX_FORMAT);
}

static const char *ipp_mtrl(sMaterial *m, sInt *variant)
{
  *variant = 0;
  IppHelper2 *h = gIppCtx->IppHelper;
  if (m == h->MtrlCopy) return "copy";
  if (m == h->MtrlSampleLine9) return "line9";
  if (m == h->MtrlSampleRect16) return "rect16";
  if (m == h->MtrlSampleRect16AW) {
    *variant = 1;
    return "rect16";
  }
  if (gIppNode && cls_is(gIppNode->Op, "Bloom")) {
    RNBloom *n = (RNBloom *)gIppNode;
    if (m == (sMaterial *)n->MtrlMask) {
      sInt e = n->MtrlMask->Extra;
      *variant = ((e & 0x02) ? 1 : 0) | ((e & 0x04) ? 2 : 0) | ((e & 0x08) ? 4 : 0) | ((e & 0x10) ? 8 : 0) | ((e & 0x40) ? 0x10 : 0) | ((e & 0x80) ? 0x20 : 0);
      return "bloommask";
    }
    if (m == (sMaterial *)n->MtrlComp) {
      *variant = n->MtrlComp->Extra & 3;
      return "bloomcomp";
    }
  }
  if (gIppNode && cls_is(gIppNode->Op, "SSAO")) {
    RNSSAO *n = (RNSSAO *)gIppNode;
    if (m == n->MtrlSSAO) {
      Wz4IppSSAOMain *s = (Wz4IppSSAOMain *)n->MtrlSSAO;
      *variant = s->SampleLevel | (s->FogMode ? 4 : 0);
      return "ssao";
    }
    if (m == n->MtrlFinish) {
      *variant = ((Wz4IppSSAOFinish *)n->MtrlFinish)->Output;
      return "ssaofin";
    }
  }
  if (gIppNode && cls_is(gIppNode->Op, "DepthOfField2")) {
    RNDof2 *n = (RNDof2 *)gIppNode;
    if (m == n->MtrlCoC) return "coc";
    if (m == n->MtrlDof) {
      *variant = ((Wz4IppSampleDof2 *)n->MtrlDof)->Debug;
      return "dof2";
    }
  }
  return "?";
}

void IppRecDraw()
{
  if (!gIppOut || !gIppMtrl) return;
  char b[96];
  sInt variant;
  const char *name = ipp_mtrl(gIppMtrl, &variant);
  ipp_tex(b, gIppTarget);
  fprintf(gIppOut, "q %s %s/%d", b, name, variant);
  sInt last = -1;
  for (sInt i = 0; i < sMTRL_MAXTEX; i++)
    if (gIppMtrl->Texture[i]) last = i;
  for (sInt i = 0; i <= last; i++) {
    ipp_tex(b, gIppMtrl->Texture[i]);
    fprintf(gIppOut, " %s", b);
  }
  fprintf(gIppOut, " ps=%d:%08x", gIppPsCount, hash_words(gIppPs, gIppPsCount));
  if (gIppVerbose)
    for (sInt i = 0; i < gIppPsCount; i++) fprintf(gIppOut, "%s%g", i % 4 ? "," : " | ", *(const float *)&gIppPs[i]);
  fprintf(gIppOut, "\n");
}

void sInitGfxCommon();
static void ipp_control_begin(Wz4RenderContext *ctx, sInt zonly)
{
  gIppCtx = ctx;
  static sInt once = 0;
  if (!once) {
    // the vertex formats are made when a graphics device starts, which this program never does; IppHelper2 made its geometry before they existed
    once = 1;
    if (!sVertexFormatDouble) sInitGfxCommon();
    delete ctx->IppHelper->GeoDouble;
    ctx->IppHelper->GeoDouble = new sGeometry(sGF_QUADLIST, sVertexFormatDouble);
  }
  sRTMan->SetScreen(ctx->RTSpec);
  fprintf(gIppOut, "ctl %d z=%d screen=%dx%d\n", gCtl, zonly, ctx->ScreenX, ctx->ScreenY);
}

// RenderControl, the part around the Z pass: the target (ExpensiveIPPQuality is what a fresh wDocument has: 2)
static void ipp_z_begin(Wz4RenderContext *ctx)
{
  sInt zbX = ctx->ScreenX, zbY = ctx->ScreenY;
  switch (Doc->EditOptions.ExpensiveIPPQuality) {
  case 0:
    zbX = ctx->ScreenX / 4;
    zbY = ctx->ScreenY / 4;
    break;
  case 1:
    zbX = ctx->ScreenX / 2;
    zbY = ctx->ScreenY / 2;
    break;
  }
  ctx->ZTarget = sRTMan->Acquire(zbX, zbY, sTEX_2D | sTEX_NOMIPMAPS | sTEX_ARGB16F);
}

static void ipp_z_end(Wz4RenderContext *ctx)
{
  if (ctx->RenderFlags & wRF_RenderZLowres) {
    if (Doc->EditOptions.ExpensiveIPPQuality > 0) {
      ctx->ZTargetLowRes = sRTMan->Acquire(ctx->ScreenX / 4, ctx->ScreenY / 4, sTEX_2D | sTEX_NOMIPMAPS | sTEX_ARGB16F);
      ctx->IppHelper->Copy(ctx->ZTargetLowRes, ctx->ZTarget);
    } else {
      sRTMan->AddRef(ctx->ZTarget);
      ctx->ZTargetLowRes = ctx->ZTarget;
    }
  }
}

static void ipp_control_end(Wz4RenderContext *ctx)
{
  char a[64], b[64];
  ipp_tex(a, ctx->ZTarget);
  ipp_tex(b, ctx->ZTargetLowRes);
  fprintf(gIppOut, "z %s %s\n", a, b);
  if (ctx->ZTarget) {
    sRTMan->Release(ctx->ZTarget);
    ctx->ZTarget = 0;
  }
  if (ctx->ZTargetLowRes) {
    sRTMan->Release(ctx->ZTargetLowRes);
    ctx->ZTargetLowRes = 0;
  }
  sRTMan->FinishScreen();
}
