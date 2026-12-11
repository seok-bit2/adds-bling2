// Everything that talks to Premiere. The UI (main.js) only calls these functions.
// API calls follow Adobe's UXP Premiere Pro reference (25.6+).
const ppro = require('premierepro');
const P = require('./params.js');

class BlingError extends Error {}
const fail = (msg) => { throw new BlingError(msg); };

// ---------- selection ----------
async function context() {
  const project = await ppro.Project.getActiveProject();
  if (!project) return null;
  const sequence = await project.getActiveSequence();
  if (!sequence) return null;
  const items = await (await sequence.getSelection()).getTrackItems();
  const clips = items.filter((x) => x instanceof ppro.VideoClipTrackItem);
  if (clips.length !== 1) return { project, sequence, clip: null, count: clips.length };
  const clip = clips[0];
  const [name, start, end, trackIndex] = await Promise.all([clip.getName(), clip.getStartTime(), clip.getEndTime(), clip.getTrackIndex()]);
  const key = [project.guid.toString(), sequence.guid.toString(), trackIndex, start.ticks].join('|');
  return { project, sequence, clip, name, start, end, trackIndex, key };
}

// ---------- effect + parameters ----------
async function findEffect(clip) {
  const chain = await clip.getComponentChain();
  for (let i = 0; i < chain.getComponentCount(); i++) {
    const c = chain.getComponentAtIndex(i);
    if (P.MATCH_NAME.test(await c.getMatchName())) return { chain, component: c };
  }
  return { chain, component: null };
}

function paramMap(component) {
  const map = {};
  for (let i = 0; i < component.getParamCount(); i++) {
    const p = component.getParam(i);
    map[p.displayName] = p;
  }
  return map;
}

function transaction(project, title, build) {
  let ok = false;
  project.lockedAccess(() => {
    ok = project.executeTransaction((compound) => build(compound), title);
  });
  if (!ok) fail('프리미어가 변경을 완료하지 못했습니다.');
}

async function ensureEffect(ctx) {
  let { chain, component } = await findEffect(ctx.clip);
  if (component) return component;
  const names = await ppro.VideoFilterFactory.getMatchNames();
  const match = names.find((n) => P.MATCH_NAME.test(n));
  if (!match) fail('보정 엔진이 설치되지 않았습니다. 설치 파일을 다시 실행하고 프리미어를 재시작해 주세요.');
  const created = await ppro.VideoFilterFactory.createComponent(match);
  transaction(ctx.project, 'ADD\'S Bling 추가', (c) => c.addAction(chain.createAppendComponentAction(created)));
  ({ component } = await findEffect(ctx.clip));
  if (!component) fail('보정 효과를 추가하지 못했습니다.');
  // give the clip its own analysis cache id
  await setValues(ctx, { [P.ANALYSIS_ID]: 1 + Math.floor(Math.random() * 999998) }, 'ADD\'S Bling 준비', component);
  return component;
}

// values: { displayName: number | boolean | {r,g,b} }
async function setValues(ctx, values, title = 'ADD\'S Bling 설정', component = null) {
  if (!component) ({ component } = await findEffect(ctx.clip));
  if (!component) fail('먼저 룩을 골라 보정을 적용해 주세요.');
  const params = paramMap(component);
  transaction(ctx.project, title, (compound) => {
    for (const [name, v] of Object.entries(values)) {
      const p = params[name];
      if (!p) fail('보정 엔진 버전이 맞지 않습니다. 다시 설치해 주세요. (' + name + ')');
      const value = v && typeof v === 'object' ? new ppro.Color(v.r, v.g, v.b, 1) : v;
      compound.addAction(p.createSetValueAction(p.createKeyframe(value), true));
    }
  });
}

async function readValues(ctx) {
  const { component } = await findEffect(ctx.clip);
  if (!component) return null;
  const params = paramMap(component), time = await ctx.sequence.getPlayerPosition(), out = {};
  for (const name of Object.values(P)) {
    if (typeof name !== 'string' || !params[name]) continue;
    out[name] = (await params[name].getValueAtTime(time)).value;
  }
  return out;
}

// ---------- step 2: analyse every frame of the clip ----------
// Premiere renders each frame through the effect with 분석 모드 on; the effect stores
// faces + skin for that frame in its cache. Tiny JPEG exports are thrown away.
async function frameInfo(ctx) {
  const settings = await ctx.sequence.getSettings();
  const rate = await settings.getVideoFrameRate();
  const fps = rate.value;
  const first = Math.round(ctx.start.seconds * fps), last = Math.round(ctx.end.seconds * fps);
  return { fps, first, count: Math.max(1, last - first) };
}

async function analyzeClip(ctx, onProgress, isCancelled) {
  await ensureEffect(ctx);
  const { fps, first, count } = await frameInfo(ctx);
  const tmp = await require('uxp').storage.localFileSystem.getTemporaryFolder();
  const frame = await ctx.sequence.getFrameSize();
  const w = 640, h = Math.max(2, Math.round(640 * frame.height / frame.width / 2) * 2);
  await setValues(ctx, { [P.ANALYZE_MODE]: true }, 'ADD\'S Bling 분석 시작');
  const t0 = Date.now();
  try {
    for (let i = 0; i < count; i++) {
      if (isCancelled()) return false;
      const t = ppro.TickTime.createWithSeconds((first + i + 0.5) / fps);
      await ppro.Exporter.exportSequenceFrame(ctx.sequence, t, 'bling_analysis.jpg', tmp.nativePath, w, h);
      const done = i + 1, elapsed = (Date.now() - t0) / 1000;
      onProgress({ done, total: count, eta: Math.round(elapsed / done * (count - done)) });
    }
    return true;
  } finally {
    await setValues(ctx, { [P.ANALYZE_MODE]: false }, 'ADD\'S Bling 분석 완료');
  }
}

// ---------- step 3: render the clip to a file and put it above the clip ----------
async function renderClip(ctx, presetPath, onProgress) {
  const seq = ctx.sequence;
  const [oldIn, oldOut] = await Promise.all([seq.getInPoint(), seq.getOutPoint()]);
  const dir = ctx.project.path.replace(/[\\/][^\\/]*$/, '');
  const safe = ctx.name.replace(/[^\w가-힣.-]+/g, '_').replace(/\.[^.]+$/, '');
  const outPath = `${dir}/Bling 렌더/${safe}_bling_${Date.now()}.mov`;
  try { await require('fs').mkdir(`${dir}/Bling 렌더`, { recursive: true }); } catch (e) { /* already there */ }

  transaction(ctx.project, 'ADD\'S Bling 렌더 구간', (c) => {
    c.addAction(seq.createSetInPointAction(ctx.start));
    c.addAction(seq.createSetOutPointAction(ctx.end));
  });
  const encoder = ppro.EncoderManager.getManager();
  const E = ppro.Constants.EncoderEvent;
  const t0 = Date.now();
  let finish;
  const finished = new Promise((resolve) => { finish = resolve; });
  const handlers = {
    [E.RENDER_PROGRESS]: (e) => {
      // event payload is not documented; accept a 0..1 or 0..100 progress value
      let p = e && (e.progress ?? e.percent ?? e.value);
      if (typeof p === 'number') { if (p > 1) p /= 100; onProgress({ fraction: p, elapsed: (Date.now() - t0) / 1000 }); }
      else onProgress({ fraction: null, elapsed: (Date.now() - t0) / 1000 });
    },
    [E.RENDER_COMPLETE]: () => finish('done'),
    [E.RENDER_ERROR]: () => finish('error'),
    [E.RENDER_CANCEL]: () => finish('cancel')
  };
  for (const [ev, h] of Object.entries(handlers)) ppro.EventManager.addEventListener(encoder, ev, h);
  let result;
  try {
    const started = await encoder.exportSequence(seq, ppro.Constants.ExportType.IMMEDIATELY, outPath, presetPath || '', false);
    if (!started) fail('렌더를 시작하지 못했습니다. 렌더 설정(프리셋)을 확인해 주세요.');
    result = await finished;
  } finally {
    for (const [ev, h] of Object.entries(handlers)) ppro.EventManager.removeEventListener(encoder, ev, h);
    transaction(ctx.project, 'ADD\'S Bling 구간 복원', (c) => {
      c.addAction(seq.createSetInPointAction(oldIn));
      c.addAction(seq.createSetOutPointAction(oldOut));
    });
  }
  if (result !== 'done') fail(result === 'cancel' ? '렌더를 취소했습니다.' : '렌더 중 오류가 났습니다.');

  // import and lay the rendered clip on the track above, same start time
  await ctx.project.importFiles([outPath], true, await ctx.project.getRootItem(), false);
  const root = await ctx.project.getRootItem();
  const fileName = outPath.split('/').pop();
  const item = (await root.getItems()).find((x) => x.name === fileName);
  if (!item) return { outPath, placed: false };
  const editor = ppro.SequenceEditor.getEditor(seq);
  const audioTracks = await seq.getAudioTrackCount();
  transaction(ctx.project, 'ADD\'S Bling 렌더 배치', (c) => {
    c.addAction(editor.createOverwriteItemAction(item, ctx.start, ctx.trackIndex + 1, audioTracks));
  });
  return { outPath, placed: true };
}

async function selectAtPlayhead() {
  const project = await ppro.Project.getActiveProject();
  const sequence = project && await project.getActiveSequence();
  if (!sequence) fail('타임라인을 먼저 열어 주세요.');
  const pos = await sequence.getPlayerPosition();
  for (let i = (await sequence.getVideoTrackCount()) - 1; i >= 0; i--) {
    const track = await sequence.getVideoTrack(i);
    if (await track.isMuted()) continue;
    for (const clip of track.getTrackItems(ppro.Constants.TrackItemType.CLIP, false)) {
      const s = await clip.getStartTime(), e = await clip.getEndTime();
      if (s.seconds <= pos.seconds && pos.seconds < e.seconds && !(await clip.isDisabled())) {
        project.lockedAccess(() => ppro.TrackItemSelection.createEmptySelection((sel) => { sel.addItem(clip); sequence.setSelection(sel); }));
        return true;
      }
    }
  }
  fail('현재 위치에 비디오 클립이 없습니다.');
}

module.exports = { BlingError, context, ensureEffect, setValues, readValues, analyzeClip, renderClip, selectAtPlayhead };
