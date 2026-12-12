#!/usr/bin/env python3
"""Writes tools/oracle/patches/{wz4_demo2,wz4_mesh,wz4_demo2nodes,wz4_ipp,tron}.cpp.diff: the recording hooks of the oracle's -frames mode, and
{wz4_modmtrlsc.cpp,wz4_modmtrl.hpp,wz4_modmtrlmod.cpp}.diff: what lets the original's ShaderCreator run on Linux for -shaders: the generated HLSL is handed to
a hook instead of D3DCompile, the DX9 text paths are enabled for the blank renderer, the texture capabilities are claimed.

The hooks only replace what draws (render targets, geometry, shaders) by a call into tools/oracle/oracle.cpp that prints what the original decided:
the order in which nodes are simulated, their evaluated parameters, every RenderControl (camera, clear, light environments, matrices of every node),
every Wz4Mesh::Render/RenderInst (which clusters survive the frustum test), the Layer2D quads and the post effects of a pass. The logic around them
(Simulate, Transform, Prepare, Render, RecFlags, the clip and camera code) is the original's, unchanged. Run with FR_PUBLIC set to a checkout of
github.com/farbrausch/fr_public: its sources are read, never modified; the diffs are what build_oracle.sh applies to its private copy.
"""
import os, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
FR_PUBLIC = os.environ.get('FR_PUBLIC') or sys.exit('set FR_PUBLIC to a checkout of https://github.com/farbrausch/fr_public')
VENDOR = os.path.join(FR_PUBLIC, 'altona_wz4/wz4/wz4frlib')
ALTONA = os.path.join(FR_PUBLIC, 'altona_wz4/altona/main')
PATCHES = os.path.join(HERE, 'patches')


def edit(text, old, new, count=1):
    if '\r\n' in text:  # some of the original's sources have DOS line ends
        old = old.replace('\n', '\r\n')
        new = new.replace('\n', '\r\n')
    if text.count(old) < 1:
        sys.exit('hook point not found: ' + old[:70])
    return text.replace(old, new, count)


def after_includes(text, decl):
    """after the last #include of the file's first 60 lines"""
    nl = '\r\n' if '\r\n' in text else '\n'
    lines = text.split(nl)
    last = max(i for i, l in enumerate(lines[:60]) if l.startswith('#include'))
    lines[last + 1:last + 1] = decl.rstrip('\n').split('\n')
    return nl.join(lines)


def make(name, edits, base=None):
    src = os.path.join(base or VENDOR, name)
    with tempfile.TemporaryDirectory() as t:
        work = os.path.join(t, name)
        with open(src, 'rb') as f:
            data = f.read()
        open(work, 'wb').write(data)
        text = open(work, 'rb').read().decode('latin-1')
        for e in edits:
            text = e(text)
        open(work, 'wb').write(text.encode('latin-1'))
        out = subprocess.run(['diff', '-u', src, work], capture_output=True)
        diff = out.stdout.decode('latin-1').replace(work, 'b/' + name).replace(src, 'a/' + name)
        open(os.path.join(PATCHES, name + '.diff'), 'wb').write(diff.encode('latin-1'))
        print('%s.diff: %d bytes' % (name, len(diff)))


DECL = '''// oracle: recording hooks (tools/oracle/oracle.cpp)
extern sInt gFrameRec;
'''

demo2_decl = DECL + '''void FrameRecSimulateCalc(Wz4RenderNode *);
void FrameRecSimulateChilds(Wz4RenderNode *);
void FrameRecControl(Wz4RenderContext *,Wz4RenderNode *,sInt clrflg,sU32 clrcol,sInt zonly);
'''
make('wz4_demo2.cpp', [
    lambda t: edit(t, '#include "base/devices.hpp"\n', '#include "base/devices.hpp"\n' + demo2_decl),
    lambda t: edit(t, 'void Wz4RenderNode::SimulateCalc(Wz4RenderContext *ctx)\n{\n', 'void Wz4RenderNode::SimulateCalc(Wz4RenderContext *ctx)\n{\n  if(gFrameRec) FrameRecSimulateCalc(this);\n'),
    lambda t: edit(t, 'void Wz4RenderNode::SimulateChilds(Wz4RenderContext *ctx)\n{\n  Wz4RenderNode *c;\n', 'void Wz4RenderNode::SimulateChilds(Wz4RenderContext *ctx)\n{\n  Wz4RenderNode *c;\n  if(gFrameRec) FrameRecSimulateChilds(this);\n'),
    lambda t: edit(t, 'void Wz4RenderContext::RenderControl(Wz4RenderNode *root,sInt clrflg,sU32 clrcol,const sTargetSpec &spec)\n{\n', 'void Wz4RenderContext::RenderControl(Wz4RenderNode *root,sInt clrflg,sU32 clrcol,const sTargetSpec &spec)\n{\n  if(gFrameRec) { FrameRecControl(this,root,clrflg,clrcol,0); return; }\n'),
    lambda t: edit(t, 'void Wz4RenderContext::RenderControlZ(Wz4RenderNode *root,const sTargetSpec &spec)\n{\n', 'void Wz4RenderContext::RenderControlZ(Wz4RenderNode *root,const sTargetSpec &spec)\n{\n  if(gFrameRec) { FrameRecControl(this,root,0,0,1); return; }\n'),
])

mesh_decl = DECL + '''void FrameRecMesh(Wz4Mesh *m,sInt kind,sInt flags,sInt index,sInt mc,const sMatrix34CM *mats,const sFrustum *fr);
'''
make('wz4_mesh.cpp', [
    # werkkzeug's MakePath has a parameter more than the Windows-only text code the oracle stubs out (this was the whole of the older patch)
    lambda t: edit(t, 'void Wz4Mesh::MakePath(const sChar *path,sF32 extrude,sF32 maxErr,sInt flags)', 'void Wz4Mesh::MakePath(const sChar *path,sF32 extrude,sF32 maxErr,sF32 weldThreshold,sInt flags)'),
    lambda t: after_includes(t, mesh_decl),
    lambda t: edit(t, 'void Wz4Mesh::BeforeFrame(sInt lightenv,sInt matcount,const sMatrix34CM *mat)\n{\n', 'void Wz4Mesh::BeforeFrame(sInt lightenv,sInt matcount,const sMatrix34CM *mat)\n{\n  if(gFrameRec) { if(!BBoxValid) ChargeBBox(); FrameRecMesh(this,0,0,lightenv,matcount,mat,0); return; }\n'),
    lambda t: edit(t, 'void Wz4Mesh::Render(sInt flags,sInt index,const sMatrix34CM *mat,sF32 time,const sFrustum &fr)\n{\n', 'void Wz4Mesh::Render(sInt flags,sInt index,const sMatrix34CM *mat,sF32 time,const sFrustum &fr)\n{\n  if(gFrameRec) { if(!BBoxValid) ChargeBBox(); FrameRecMesh(this,1,flags,index,1,mat,&fr); return; }\n'),
    lambda t: edit(t, 'void Wz4Mesh::RenderInst(sInt flags,sInt index,sInt mc,const sMatrix34CM *mats,sU32 *colors)\n{\n', 'void Wz4Mesh::RenderInst(sInt flags,sInt index,sInt mc,const sMatrix34CM *mats,sU32 *colors)\n{\n  if(gFrameRec) { FrameRecMesh(this,2,flags,index,mc,mats,0); return; }\n'),
])

nodes_decl = DECL + '''void FrameRecLayerQuad(Wz4RenderNode *,const sF32 *quad);
void FrameRecLayerDraw(Wz4RenderNode *,sInt mode);
'''
make('wz4_demo2nodes.cpp', [
    lambda t: edit(t, '#include "wz4_ipp_shader.hpp"\n', '#include "wz4_ipp_shader.hpp"\n' + nodes_decl),
    lambda t: edit(t, '  Geo->BeginLoadVB(4,sGD_FRAME,&vp);\n  vp[0].Init(r.x0-0.5f,r.y0-0.5f,z,col,uv0.x0,uv0.y0,uv1.x0,uv1.y0);',
                   '  if(gFrameRec)\n  {\n    sF32 q[16] = { r.x0,r.y0,r.x1,r.y1, uv0.x0,uv0.y0,uv0.x1,uv0.y1, uv1.x0,uv1.y0,uv1.x1,uv1.y1, z,0,0,0 };\n    ((sU32 *)q)[13] = col;\n    FrameRecLayerQuad(this,q);\n    return;\n  }\n  Geo->BeginLoadVB(4,sGD_FRAME,&vp);\n  vp[0].Init(r.x0-0.5f,r.y0-0.5f,z,col,uv0.x0,uv0.y0,uv1.x0,uv1.y0);'),
    lambda t: edit(t, 'void RNLayer2D::Render(Wz4RenderContext *ctx)\n{\n', 'void RNLayer2D::Render(Wz4RenderContext *ctx)\n{\n  if(gFrameRec) { FrameRecLayerDraw(this,ctx->RenderMode & sRF_TARGET_MASK); return; }\n'),
])

eff_decl = DECL + '''extern sInt gIppRec;
void FrameRecEffect(Wz4RenderNode *,Wz4RenderContext *);
'''
# (-ipp): the post effects run for real on a renderer that draws nothing and writes down what it is asked to draw
make('wz4_ipp.hpp', [
    lambda t: edit(t, 'class IppHelper2\n{\n', 'class IppHelper2\n{\npublic:\n'),
    lambda t: edit(t, 'class RNDof2 : public Wz4RenderNode\n{\n', 'class RNDof2 : public Wz4RenderNode\n{\npublic:\n'),
    lambda t: edit(t, 'class RNSSAO : public Wz4RenderNode\n{\n', 'class RNSSAO : public Wz4RenderNode\n{\npublic:\n'),
])
make('tron.hpp', [
    lambda t: edit(t, 'class RNBloom : public Wz4RenderNode\n{  \n', 'class RNBloom : public Wz4RenderNode\n{  \npublic:\n'),
])
make('wz4_ipp.cpp', [
    lambda t: edit(t, '#include "shadercomp\\shadercomp.hpp"', '#include "shadercomp/shadercomp.hpp"'),
    lambda t: edit(t, '#include "shadercomp\\shaderdis.hpp"', '#include "shadercomp/shaderdis.hpp"'),
    lambda t: after_includes(t, eff_decl),
    lambda t: edit(t, 'void RNDof2::Render(Wz4RenderContext *ctx)\n{\n  RenderChilds(ctx);\n', 'void RNDof2::Render(Wz4RenderContext *ctx)\n{\n  RenderChilds(ctx);\n  if(gFrameRec) { if((ctx->RenderMode & sRF_TARGET_MASK)==sRF_TARGET_MAIN) FrameRecEffect(this,ctx); if(!gIppRec) return; }\n'),
    lambda t: edit(t, 'void RNSSAO::Render(Wz4RenderContext *ctx)\n{\n  RenderChilds(ctx);\n', 'void RNSSAO::Render(Wz4RenderContext *ctx)\n{\n  RenderChilds(ctx);\n  if(gFrameRec) { if((ctx->RenderMode & sRF_TARGET_MASK)==sRF_TARGET_MAIN) FrameRecEffect(this,ctx); if(!gIppRec) return; }\n'),
])
make('tron.cpp', [
    lambda t: after_includes(t, eff_decl),
    lambda t: edit(t, 'void RNBloom::Render(Wz4RenderContext *ctx)\n{\n  RenderChilds(ctx);\n', 'void RNBloom::Render(Wz4RenderContext *ctx)\n{\n  RenderChilds(ctx);\n  if(gFrameRec) { if((ctx->RenderMode & sRF_TARGET_MASK)==sRF_TARGET_MAIN) FrameRecEffect(this,ctx); if(!gIppRec) return; }\n'),
])


# ---- the shader generator (-shaders) ----
sc_decl = DECL + '''void ShaderDumpBegin(sInt shadertype,const sChar *text);
void ShaderDumpPara(const sChar *name,sInt type,sInt index);
void ShaderDumpBind(const sChar *name,sInt type,sInt bind,sInt index);
void ShaderDumpInput(const sChar *name,sInt type,sInt index);
void ShaderDumpTex(sInt slot,sInt flags,Texture2D *tex);
void ShaderDumpEnd();
'''
make('wz4_modmtrlsc.cpp', [
    lambda t: edit(t, '#include "shadercomp/shaderdis.hpp"\n', '#include "shadercomp/shaderdis.hpp"\n' + sc_decl),
    lambda t: edit(t, '#if sRENDERER==sRENDER_DX9\n  const sChar *psp', '#if sRENDERER==sRENDER_DX9 || sRENDERER==sRENDER_BLANK\n  const sChar *psp'),
    lambda t: edit(t, '#if sRENDERER==sRENDER_DX9\n  sFORALL(Texs,t)', '#if sRENDERER==sRENDER_DX9 || sRENDERER==sRENDER_BLANK\n  sFORALL(Texs,t)'),
    lambda t: edit(t, '#if sRENDERER==sRENDER_DX9\n  sFORALL(Uniforms,r)', '#if sRENDERER==sRENDER_DX9 || sRENDERER==sRENDER_BLANK\n  sFORALL(Uniforms,r)'),
    lambda t: edit(t, '  // compile\n\n  sInt len = sGetStringLen(tb.Get());', '''  // compile

  if(gFrameRec)
  {
    ShaderDumpBegin(ShaderType,tb.Get());
    sFORALL(Paras,r) ShaderDumpPara(r->Name,r->Type,r->Index);
    sFORALL(Binds,r) ShaderDumpBind(r->Name,r->Type,r->Bind,r->Index);
    sFORALL(Inputs,r) ShaderDumpInput(r->Name,r->Type,r->Index);
    sFORALL(Texs,t) ShaderDumpTex(t->Slot,t->Flags,t->Tex2D);
    ShaderDumpEnd();
    return 0;
  }

  sInt len = sGetStringLen(tb.Get());'''),
    lambda t: edit(t, '      mtrl->TBind[slot] = mtb | t->Slot;\n', '      (void)mtb;\n'),
])
make('wz4_modmtrl.cpp', [
    lambda t: after_includes(t, DECL),
    lambda t: edit(t, '  if(!vs || !ps || !vf || cm->VSPara.GetError()', '  if((!gFrameRec && (!vs || !ps)) || !vf || cm->VSPara.GetError()'),
])
make('wz4_modmtrl.hpp', [
    lambda t: edit(t, 'class ModMtrl : public Wz4Mtrl\n{\n', 'class ModMtrl : public Wz4Mtrl\n{\npublic:\n'),
    lambda t: edit(t, 'class ModMtrlParaAssign\n{\n', 'class ModMtrlParaAssign\n{\npublic:\n'),   # -consts reads which floats the copy loop writes
])
make('wz4_modmtrlmod.cpp', [
    lambda t: edit(t, '    sGetGraphicsCaps(caps);\n    sc->FragBegin(Name);', '    sGetGraphicsCaps(caps);\n    caps.Texture2D = ~0ULL; caps.VertexTex2D = ~0ULL;   // oracle: the reference GPU showed every texture\n    sc->FragBegin(Name);'),
])


# ---- what the renderer is asked to draw (-ipp) ----
ipp_decl = '''// oracle: what the post effects ask the renderer for (tools/oracle/oracle_ipp.inc); weak: the tools that link this file do not have them
extern void IppRecSet(sMaterial *,sCBufferBase **,sInt) __attribute__((weak));
extern void IppRecDraw() __attribute__((weak));
'''
make('graphics_blank.cpp', [
    lambda t: after_includes(t, ipp_decl),
    lambda t: edit(t, 'void sGeometry::Draw()\n{\n}', 'void sGeometry::Draw()\n{\n  if(IppRecDraw) IppRecDraw();\n}'),
    lambda t: edit(t, 'void sMaterial::Set(sCBufferBase **cbuffers,sInt cbcount,sBool additive)\n{\n}', 'void sMaterial::Set(sCBufferBase **cbuffers,sInt cbcount,sBool additive)\n{\n  if(IppRecSet) IppRecSet(this,cbuffers,cbcount);\n}'),
], ALTONA + '/base')
make('graphics.hpp', [
    # a constant buffer starts as zeroes: what the original never writes (padding, unused registers) is then the same in every run
    lambda t: edit(t, '    Mask = CBMask<Type::RegStart,Type::RegCount>::Mask;\n    void *D = (void*)&Data;', '    sSetMem(&Storage,0,sizeof(Type));\n    Mask = CBMask<Type::RegStart,Type::RegCount>::Mask;\n    void *D = (void*)&Data;'),
], ALTONA + '/base')
make('ipp.cpp', [
    lambda t: after_includes(t, 'extern void IppRecTarget(sTexture2D *) __attribute__((weak));\n'),
    lambda t: edit(t, 'void sRenderTargetManager_::SetTarget(sTexture2D *tex,sInt clrflags,sU32 clrcol,sTexture2D *dep)\n{\n', 'void sRenderTargetManager_::SetTarget(sTexture2D *tex,sInt clrflags,sU32 clrcol,sTexture2D *dep)\n{\n  if(IppRecTarget) IppRecTarget(tex);\n'),
], ALTONA + '/util')
