// Panel UI. Premiere work lives in bridge.js; this file only reacts to clicks.
const { entrypoints } = require('uxp');
const bridge = require('./bridge.js');
const P = require('./params.js');

const $ = (id) => document.getElementById(id);

// Later tabs are added here (own names, see plan). Each needs a matching content element.
const TABS = [{ id: 'quick', label: '빠른 보정' }];

const LOOKS = [
  { name: '자연스럽게', desc: '결만 정돈', ball: '#e9c9b0' },
  { name: '방송', desc: '추천 · 화사+글로우', ball: '#f4d6c0' },
  { name: '화사하게', desc: '톤 업 강하게', ball: '#fbe6d6' },
  { name: '남성 출연자', desc: '혈색만 은은하게', ball: '#d9b597' }
];
const QUICK = [['자연', '#C98282'], ['로즈', '#D9607A'], ['코랄', '#E8826A'], ['핑크', '#E7899E'], ['레드', '#C23A44'], ['베리', '#9C3E5C']];
const PALETTE = [
  ['누드 베이지', '#C9917E'], ['누드 로즈', '#C47F7F'], ['말린 장미', '#B0646C'], ['모브', '#A86A82'], ['플럼', '#8A3E5E'], ['와인', '#7A2638'],
  ['베이비 핑크', '#EBA0B0'], ['핑크', '#E7899E'], ['로즈', '#D9607A'], ['푸시아', '#D2477A'], ['체리', '#B8304A'], ['레드', '#C23A44'],
  ['피치', '#F0A58A'], ['코랄', '#E8826A'], ['오렌지 코랄', '#E66A4E'], ['살몬', '#E28C7A'], ['브릭', '#A84A3A'], ['테라코타', '#B8604A']
];

const state = { ctx: null, look: 1, amount: 100, lipOn: true, lipColor: '#C98282', lipAmount: 50, busy: false, analyzed: false, cancel: false };

function status(text, err = false) { $('status').textContent = text || ''; $('status').className = err ? 'status err' : 'status'; }
function hexToRgb(h) { const n = parseInt(h.slice(1), 16); return { r: ((n >> 16) & 255) / 255, g: ((n >> 8) & 255) / 255, b: (n & 255) / 255 }; }
function rgbToHex(c) { const t = (v) => Math.round(v * 255).toString(16).padStart(2, '0'); return ('#' + t(c.red ?? c.r) + t(c.green ?? c.g) + t(c.blue ?? c.b)).toUpperCase(); }
function el(tag, cls, text) { const e = document.createElement(tag); if (cls) e.className = cls; if (text != null) e.textContent = text; return e; }
function onTap(e, fn) {
  e.addEventListener('click', fn);
  e.addEventListener('keydown', (ev) => { if (ev.key === 'Enter' || ev.key === ' ') { ev.preventDefault(); fn(); } });
}

async function run(fn) {
  if (state.busy) return;
  state.busy = true;
  try { await fn(); } catch (e) { status(e instanceof bridge.BlingError ? e.message : '프리미어에서 처리하지 못했습니다. (' + (e.message || e) + ')', true); }
  finally { state.busy = false; render(); }
}

// ---------- applying values ----------
function currentValues() {
  return {
    [P.LOOK]: state.look, [P.AMOUNT]: state.amount, [P.LIP_ON]: state.lipOn,
    [P.LIP_COLOR]: hexToRgb(state.lipColor), [P.LIP_AMOUNT]: state.lipAmount
  };
}
async function apply(values, title) {
  if (!state.ctx || !state.ctx.clip) throw new bridge.BlingError('타임라인에서 클립 하나를 선택해 주세요.');
  await bridge.ensureEffect(state.ctx);
  await bridge.setValues(state.ctx, values, title);
  status('적용됨 · 프로그램 모니터에서 확인하세요.');
}
let pending = null;
function applySoon(values, title) {  // slider drags: send the last value only
  clearTimeout(pending);
  pending = setTimeout(() => run(() => apply(values, title)), 120);
}

// ---------- building the UI ----------
function buildTabs() {
  TABS.forEach((t, i) => { const e = el('div', 'tab' + (i ? '' : ' active'), t.label); $('tabs').appendChild(e); });
}

function buildLooks() {
  LOOKS.forEach((l, i) => {
    const card = el('div', 'look'); card.setAttribute('role', 'button'); card.tabIndex = 0;
    const ball = el('div', 'ball'); ball.style.backgroundColor = l.ball;
    card.appendChild(ball); card.appendChild(el('strong', null, l.name)); card.appendChild(el('span', null, l.desc));
    onTap(card, () => run(async () => {
      state.look = i;
      if (i === 3) { state.lipOn = true; state.lipColor = '#C98282'; state.lipAmount = 25; }  // men: lips barely tinted
      await apply(currentValues(), 'ADD\'S Bling 룩: ' + l.name);
    }));
    $('looks').appendChild(card);
  });
}

function swatch(name, hex) {
  const s = el('div', 'sw'); s.style.backgroundColor = hex; s.title = name; s.setAttribute('role', 'button'); s.tabIndex = 0;
  s.dataset.hex = hex;
  onTap(s, () => run(async () => { state.lipOn = true; state.lipColor = hex; await apply({ [P.LIP_ON]: true, [P.LIP_COLOR]: hexToRgb(hex) }, '입술 색: ' + name); }));
  return s;
}

function buildLips() {
  const off = el('div', 'chip', '끄기'); off.id = 'lip-off'; off.setAttribute('role', 'button'); off.tabIndex = 0;
  onTap(off, () => run(async () => { state.lipOn = false; await apply({ [P.LIP_ON]: false }, '입술 색 끄기'); }));
  $('lip-quick').appendChild(off);
  QUICK.forEach(([n, h]) => $('lip-quick').appendChild(swatch(n, h)));
  const plus = el('div', 'sw', '＋'); plus.style.textAlign = 'center'; plus.style.backgroundColor = '#3a3a3a'; plus.setAttribute('role', 'button'); plus.tabIndex = 0;
  onTap(plus, () => $('lip-palette').classList.toggle('hidden'));
  $('lip-quick').appendChild(plus);
  PALETTE.forEach(([n, h]) => $('lip-grid').appendChild(swatch(n, h)));
  $('lip-hex').addEventListener('change', () => {
    const v = $('lip-hex').value.trim().toUpperCase();
    if (!/^#?[0-9A-F]{6}$/.test(v)) { status('색상은 #RRGGBB 형식으로 입력해 주세요.', true); return; }
    const hex = v[0] === '#' ? v : '#' + v;
    run(async () => { state.lipOn = true; state.lipColor = hex; await apply({ [P.LIP_ON]: true, [P.LIP_COLOR]: hexToRgb(hex) }, '입술 색: 직접 입력'); });
  });
}

function render() {
  const has = !!(state.ctx && state.ctx.clip);
  $('clip-dot').className = 'dot' + (has ? ' on' : '');
  $('clip-name').textContent = has ? state.ctx.name : (state.ctx && state.ctx.count > 1 ? '클립 하나만 선택하세요' : '클립을 선택하세요');
  [...$('looks').children].forEach((c, i) => { c.className = 'look' + (i === state.look ? ' sel' : ''); });
  $('amount').value = state.amount; $('amount-val').textContent = state.amount;
  $('lip-amount').value = state.lipAmount; $('lip-amount-val').textContent = state.lipAmount;
  $('lip-amount-box').className = state.lipOn ? '' : 'hidden';
  const all = QUICK.concat(PALETTE), hit = all.find(([, h]) => h === state.lipColor);
  $('lip-label').textContent = state.lipOn ? (hit ? hit[0] : '직접 고른 색') + ' · ' + state.lipColor : '꺼짐';
  $('lip-off').className = 'chip' + (state.lipOn ? '' : ' sel');
  document.querySelectorAll('.sw[data-hex]').forEach((s) => { s.className = 'sw' + (state.lipOn && s.dataset.hex === state.lipColor ? ' sel' : ''); });
  $('step3').className = 'step' + (state.analyzed ? '' : ' off');
  $('render').className = 'primary' + (state.analyzed ? '' : ' off');
  $('render-hint').textContent = state.analyzed ? '' : '2단계가 끝나면 켜져요';
  renderSaved();
}

// ---------- selection follow ----------
async function refresh() {
  if (state.busy) return;
  try {
    const ctx = await bridge.context();
    const changed = (ctx && ctx.key) !== (state.ctx && state.ctx.key);
    state.ctx = ctx;
    if (changed && ctx && ctx.clip) {
      const v = await bridge.readValues(ctx);
      if (v) {
        state.look = Number(v[P.LOOK]) || 0; state.amount = Math.round(Number(v[P.AMOUNT]));
        state.lipOn = !!v[P.LIP_ON]; state.lipAmount = Math.round(Number(v[P.LIP_AMOUNT]));
        if (v[P.LIP_COLOR]) state.lipColor = rgbToHex(v[P.LIP_COLOR]);
        $('mask').checked = !!v[P.SHOW_MASK];
      }
      state.analyzed = false;
      $('render-done').textContent = '';
    }
    if (changed) render();
  } catch (e) { /* project closing etc. */ }
}

// ---------- steps 2 and 3 ----------
function fmtTime(s) { s = Math.max(0, Math.round(s)); return s >= 60 ? `${Math.floor(s / 60)}분 ${s % 60}초` : `${s}초`; }

function startAnalyze() {
  run(async () => {
    if (!state.ctx || !state.ctx.clip) throw new bridge.BlingError('타임라인에서 클립 하나를 선택해 주세요.');
    state.cancel = false;
    $('analyze').className = 'primary hidden'; $('analyze-progress').className = 'progress'; $('analyze-hint').textContent = '편집은 계속하셔도 됩니다.';
    try {
      const ok = await bridge.analyzeClip(state.ctx, ({ done, total, eta }) => {
        const pct = Math.round(done / total * 100);
        $('an-pct').textContent = pct + '%'; $('an-bar').style.width = pct + '%';
        $('an-frames').textContent = `${done.toLocaleString()} / ${total.toLocaleString()} 프레임`;
        $('an-eta').textContent = '남은 시간 약 ' + fmtTime(eta);
      }, () => state.cancel);
      state.analyzed = ok;
      $('analyze-hint').textContent = ok ? '분석 완료 · 저장됨. 이제 재생이 가벼워집니다.' : '분석을 멈췄습니다. 분석된 프레임은 저장되어 있어요.';
    } finally {
      $('analyze').className = 'primary'; $('analyze-progress').className = 'progress hidden';
    }
  });
}

function startRender() {
  if (!state.analyzed) { status('먼저 2단계 분석을 해 주세요.'); return; }
  run(async () => {
    $('render').className = 'primary hidden'; $('render-progress').className = 'progress';
    try {
      const preset = localStorage.getItem('bling.renderPreset') || '';
      const r = await bridge.renderClip(state.ctx, preset, ({ fraction, elapsed }) => {
        if (fraction == null) { $('rd-pct').textContent = '렌더 중'; $('rd-bar').parentElement.className = 'bar busy'; $('rd-eta').textContent = fmtTime(elapsed) + ' 경과'; return; }
        const pct = Math.round(fraction * 100);
        $('rd-pct').textContent = pct + '%'; $('rd-bar').style.width = pct + '%';
        $('rd-eta').textContent = fraction > 0.02 ? '남은 시간 약 ' + fmtTime(elapsed / fraction * (1 - fraction)) : '';
      });
      $('render-done').textContent = r.placed ? '렌더링 완료 · 클립 위 트랙에 올렸습니다.' : '렌더링 완료 · 프로젝트에 가져왔습니다: ' + r.outPath;
    } finally {
      $('render-progress').className = 'progress hidden';
    }
  });
}

// ---------- saved looks ----------
function getSaved() { try { return JSON.parse(localStorage.getItem('bling.saved') || '[]'); } catch (e) { return []; } }
function renderSaved() {
  const root = $('saved'); while (root.firstChild) root.removeChild(root.firstChild);
  getSaved().forEach((s, i) => {
    const row = el('div', 'item'); const name = el('span', 'link', s.name); name.setAttribute('role', 'button'); name.tabIndex = 0;
    onTap(name, () => run(async () => { Object.assign(state, s.values); await apply(currentValues(), '내 보정: ' + s.name); }));
    const del = el('span', 'small', '삭제'); del.setAttribute('role', 'button'); del.tabIndex = 0;
    onTap(del, () => { const all = getSaved(); all.splice(i, 1); localStorage.setItem('bling.saved', JSON.stringify(all)); render(); });
    row.appendChild(name); row.appendChild(del); root.appendChild(row);
  });
}

function init() {
  buildTabs(); buildLooks(); buildLips();
  $('amount').addEventListener('input', () => { state.amount = Number($('amount').value); $('amount-val').textContent = state.amount; applySoon({ [P.AMOUNT]: state.amount }, '강도'); });
  $('lip-amount').addEventListener('input', () => { state.lipAmount = Number($('lip-amount').value); $('lip-amount-val').textContent = state.lipAmount; applySoon({ [P.LIP_AMOUNT]: state.lipAmount }, '입술 진하기'); });
  const hold = (on) => { $('hold').className = 'hold' + (on ? ' on' : ''); $('hold').textContent = on ? '원본 보는 중' : '누르고 있으면 원본 보기';
    if (state.ctx && state.ctx.clip) bridge.setValues(state.ctx, { [P.ORIGINAL]: on }, '원본 비교').catch(() => {}); };
  $('hold').addEventListener('pointerdown', () => hold(true));
  $('hold').addEventListener('pointerup', () => hold(false));
  $('hold').addEventListener('pointerleave', () => { if ($('hold').className.includes('on')) hold(false); });
  $('mask').addEventListener('change', () => run(() => apply({ [P.SHOW_MASK]: $('mask').checked }, '인식 영역 보기')));
  onTap($('analyze'), startAnalyze);
  onTap($('an-cancel'), () => { state.cancel = true; });
  onTap($('render'), startRender);
  onTap($('clip'), () => run(async () => { await bridge.selectAtPlayhead(); state.ctx = null; await refresh(); }));
  onTap($('save'), () => {
    const name = '내 보정 ' + (getSaved().length + 1);
    const all = getSaved(); all.push({ name, values: { look: state.look, amount: state.amount, lipOn: state.lipOn, lipColor: state.lipColor, lipAmount: state.lipAmount } });
    localStorage.setItem('bling.saved', JSON.stringify(all.slice(-12))); render(); status('저장했습니다: ' + name);
  });
  onTap($('preset'), async () => {
    const f = await require('uxp').storage.localFileSystem.getFileForOpening({ types: ['epr'] });
    if (f) { localStorage.setItem('bling.renderPreset', f.nativePath); status('렌더 설정: ' + f.name); }
  });
  render();
  refresh();
  setInterval(refresh, 1000);
}

let started = false;
entrypoints.setup({ panels: { blingPanel: { show() { if (!started) { started = true; init(); } } } } });
