/* Tier 3 Interactive Cache Eviction Visualizer + Real Benchmark Explorer */
(function () {
  const PRESETS = {
    scan: [1, 2, 3, 1, 2, 10, 11, 12, 13, 1, 2, 3, 14, 15, 16, 1, 2, 3, 1, 2],
    classic: [1, 2, 3, 4, 1, 2, 5, 1, 2, 3, 4, 5, 1, 2, 3, 5],
    zipf: [1, 1, 2, 1, 3, 1, 2, 4, 1, 5, 1, 2, 6, 1, 3, 1, 2, 7, 1, 1],
    shift: [1, 2, 3, 4, 1, 2, 3, 4, 5, 6, 7, 8, 5, 6, 7, 8, 5, 6, 7, 8],
  };

  function parseSeq(str) {
    return str.split(/[\s,;]+/).map((s) => Number(s.trim())).filter((n) => Number.isFinite(n));
  }

  function simulateAll(seq, cap) {
    const snapshots = [];
    // Initialize policies
    const fifo = { q: [], hits: 0, misses: 0, evicts: 0 };
    const lru = { q: [], hits: 0, misses: 0, evicts: 0 }; // front=MRU, back=LRU
    const clock = { slots: [], ref: [], hand: 0, hits: 0, misses: 0, evicts: 0 };
    const sieve = { q: [], handIdx: -1, hits: 0, misses: 0, evicts: 0 }; // front=newest, back=oldest
    const arc = { t1: [], t2: [], b1: [], b2: [], p: 0, hits: 0, misses: 0, evicts: 0 };
    const opt = { items: [], hits: 0, misses: 0, evicts: 0 };

    const pushSnap = (idx, key, lastStatus) => {
      snapshots.push({
        step: idx,
        key,
        policies: [
          {
            name: 'FIFO', cls: '', status: lastStatus.fifo, hits: fifo.hits, misses: fifo.misses, evicts: fifo.evicts,
            slots: fifo.q.map((k) => ({ key: k, meta: '', visited: false, hand: false })),
          },
          {
            name: 'LRU', cls: '', status: lastStatus.lru, hits: lru.hits, misses: lru.misses, evicts: lru.evicts,
            slots: lru.q.map((k, i) => ({ key: k, meta: i === 0 ? 'MRU' : i === lru.q.length - 1 ? 'LRU' : '', visited: false, hand: false })),
          },
          {
            name: 'Clock', cls: '', status: lastStatus.clock, hits: clock.hits, misses: clock.misses, evicts: clock.evicts,
            slots: clock.slots.map((k, i) => ({ key: k, meta: clock.ref[i] ? 'r=1' : 'r=0', visited: clock.ref[i], hand: i === clock.hand && clock.slots.length === cap })),
          },
          {
            name: 'SIEVE (NSDI ’24)', cls: 'sieve', status: lastStatus.sieve, hits: sieve.hits, misses: sieve.misses, evicts: sieve.evicts,
            slots: sieve.q.map((n, i) => ({ key: n.k, meta: n.v ? 'v=1' : 'v=0', visited: n.v, hand: i === sieve.handIdx })),
          },
          {
            name: 'ARC (FAST ’03)', cls: '', status: lastStatus.arc, hits: arc.hits, misses: arc.misses, evicts: arc.evicts,
            slots: [
              ...arc.t1.map((k) => ({ key: k, meta: 'T1', visited: false, hand: false })),
              ...arc.t2.map((k) => ({ key: k, meta: 'T2', visited: true, hand: false })),
            ],
          },
          {
            name: 'Belady OPT', cls: 'opt', status: lastStatus.opt, hits: opt.hits, misses: opt.misses, evicts: opt.evicts,
            slots: opt.items.map((k) => ({ key: k, meta: 'OPT', visited: false, hand: false })),
          },
        ],
      });
    };

    pushSnap(0, null, { fifo: 'idle', lru: 'idle', clock: 'idle', sieve: 'idle', arc: 'idle', opt: 'idle' });

    for (let i = 0; i < seq.length; i++) {
      const k = seq[i];
      const st = {};

      // FIFO
      if (fifo.q.includes(k)) { fifo.hits++; st.fifo = 'hit'; }
      else {
        fifo.misses++; st.fifo = 'miss';
        if (fifo.q.length >= cap) { fifo.q.shift(); fifo.evicts++; }
        fifo.q.push(k);
      }

      // LRU
      const li = lru.q.indexOf(k);
      if (li !== -1) { lru.hits++; lru.q.splice(li, 1); lru.q.unshift(k); st.lru = 'hit'; }
      else {
        lru.misses++; st.lru = 'miss';
        if (lru.q.length >= cap) { lru.q.pop(); lru.evicts++; }
        lru.q.unshift(k);
      }

      // Clock
      const ci = clock.slots.indexOf(k);
      if (ci !== -1) { clock.hits++; clock.ref[ci] = true; st.clock = 'hit'; }
      else {
        clock.misses++; st.clock = 'miss';
        if (clock.slots.length < cap) {
          clock.slots.push(k); clock.ref.push(false);
        } else {
          while (clock.ref[clock.hand]) {
            clock.ref[clock.hand] = false;
            clock.hand = (clock.hand + 1) % cap;
          }
          clock.slots[clock.hand] = k;
          clock.ref[clock.hand] = false;
          clock.hand = (clock.hand + 1) % cap;
          clock.evicts++;
        }
      }

      // SIEVE (front=0 newest, back=len-1 oldest)
      const si = sieve.q.findIndex((n) => n.k === k);
      if (si !== -1) { sieve.hits++; sieve.q[si].v = true; st.sieve = 'hit'; }
      else {
        sieve.misses++; st.sieve = 'miss';
        if (sieve.q.length >= cap) {
          if (sieve.handIdx < 0 || sieve.handIdx >= sieve.q.length) sieve.handIdx = sieve.q.length - 1;
          while (sieve.q[sieve.handIdx].v) {
            sieve.q[sieve.handIdx].v = false;
            sieve.handIdx = sieve.handIdx === 0 ? sieve.q.length - 1 : sieve.handIdx - 1;
          }
          const victim = sieve.handIdx;
          sieve.q.splice(victim, 1);
          sieve.handIdx = victim - 1; // points toward newer item, or -1 (resets to tail)
          sieve.evicts++;
        }
        sieve.q.unshift({ k, v: false });
        if (sieve.handIdx >= 0) sieve.handIdx++;
      }

      // ARC
      const arcReplace = (inB2) => {
        if (arc.t1.length > 0 && (arc.t1.length > arc.p || (inB2 && arc.t1.length === arc.p))) {
          const v = arc.t1.pop(); arc.b1.unshift(v); arc.evicts++;
        } else if (arc.t2.length > 0) {
          const v = arc.t2.pop(); arc.b2.unshift(v); arc.evicts++;
        }
      };
      const t1i = arc.t1.indexOf(k);
      const t2i = arc.t2.indexOf(k);
      if (t1i !== -1) {
        arc.hits++; arc.t1.splice(t1i, 1); arc.t2.unshift(k); st.arc = 'hit';
      } else if (t2i !== -1) {
        arc.hits++; arc.t2.splice(t2i, 1); arc.t2.unshift(k); st.arc = 'hit';
      } else {
        arc.misses++; st.arc = 'miss';
        const b1i = arc.b1.indexOf(k);
        const b2i = arc.b2.indexOf(k);
        if (b1i !== -1) {
          const d = arc.b1.length >= arc.b2.length ? 1 : Math.max(1, Math.floor(arc.b2.length / arc.b1.length));
          arc.p = Math.min(cap, arc.p + d);
          arcReplace(false);
          arc.b1.splice(b1i, 1);
          arc.t2.unshift(k);
        } else if (b2i !== -1) {
          const d = arc.b2.length >= arc.b1.length ? 1 : Math.max(1, Math.floor(arc.b1.length / arc.b2.length));
          arc.p = Math.max(0, arc.p - d);
          arcReplace(true);
          arc.b2.splice(b2i, 1);
          arc.t2.unshift(k);
        } else {
          const l1 = arc.t1.length + arc.b1.length;
          const total = l1 + arc.t2.length + arc.b2.length;
          if (l1 === cap) {
            if (arc.t1.length < cap) { arc.b1.pop(); arcReplace(false); }
            else { arc.t1.pop(); arc.evicts++; }
          } else if (total >= cap) {
            if (total >= 2 * cap) arc.b2.pop();
            arcReplace(false);
          }
          arc.t1.unshift(k);
        }
      }

      // Belady OPT
      if (opt.items.includes(k)) { opt.hits++; st.opt = 'hit'; }
      else {
        opt.misses++; st.opt = 'miss';
        if (opt.items.length >= cap) {
          let vicIdx = 0, farthest = -1;
          for (let j = 0; j < opt.items.length; j++) {
            const nxt = seq.indexOf(opt.items[j], i + 1);
            const dist = nxt === -1 ? 1e9 : nxt;
            if (dist > farthest) { farthest = dist; vicIdx = j; }
          }
          opt.items.splice(vicIdx, 1);
          opt.evicts++;
        }
        opt.items.push(k);
      }

      pushSnap(i + 1, k, st);
    }
    return snapshots;
  }

  // Simulator DOM wiring
  const presetSelect = document.getElementById('presetSelect');
  const capSlider = document.getElementById('capSlider');
  const capValue = document.getElementById('capValue');
  const seqInput = document.getElementById('seqInput');
  const btnStepBack = document.getElementById('btnStepBack');
  const btnPlay = document.getElementById('btnPlay');
  const btnStepFwd = document.getElementById('btnStepFwd');
  const btnReset = document.getElementById('btnReset');
  const stepNum = document.getElementById('stepNum');
  const stepTotal = document.getElementById('stepTotal');
  const currentReqBadge = document.getElementById('currentReqBadge');
  const streamTokens = document.getElementById('streamTokens');
  const simGrid = document.getElementById('simGrid');

  let seq = PRESETS.scan.slice();
  let snapshots = [];
  let cursor = 0;
  let timer = null;

  const stopPlay = () => {
    if (timer) { clearInterval(timer); timer = null; }
    btnPlay.textContent = 'Play ▶';
  };

  const renderSim = () => {
    const snap = snapshots[cursor];
    if (!snap) return;
    stepNum.textContent = String(snap.step);
    stepTotal.textContent = String(seq.length);
    currentReqBadge.textContent = snap.key === null ? 'Ready' : `Request key = ${snap.key}`;

    streamTokens.innerHTML = seq
      .map((k, idx) => {
        const cls = idx + 1 === snap.step ? 'tok curr' : idx + 1 < snap.step ? 'tok done' : 'tok';
        return `<span class="${cls}">${k}</span>`;
      })
      .join('');

    simGrid.innerHTML = snap.policies
      .map((p) => {
        const total = p.hits + p.misses;
        const hr = total > 0 ? (p.hits / total) * 100 : 0;
        const slotsHtml = p.slots.length === 0
          ? `<span style="color:var(--muted);font-family:var(--font-mono);font-size:.75rem">empty</span>`
          : p.slots.map((s) => `<span class="slot${s.visited ? ' visited' : ''}${s.hand ? ' hand' : ''}"><strong>${s.key}</strong>${s.meta ? `<span class="meta">${s.meta}</span>` : ''}</span>`).join('');
        return `
          <article class="pol-card ${p.cls}">
            <div class="pol-head">
              <span class="pol-name">${p.name}</span>
              <span class="status-chip ${p.status}">${p.status}</span>
            </div>
            <div class="slot-row">${slotsHtml}</div>
            <div class="pol-stats">
              <span>Hit rate: <strong>${hr.toFixed(1)}%</strong> (${p.hits}/${total})</span>
              <span>Evicts: ${p.evicts}</span>
            </div>
            <div class="bar-track"><div class="bar-fill ${p.cls === 'opt' ? 'opt' : ''}" style="width:${hr.toFixed(1)}%"></div></div>
          </article>`;
      })
      .join('');
  };

  const rebuild = () => {
    stopPlay();
    const parsed = parseSeq(seqInput.value);
    seq = parsed.length > 0 ? parsed : PRESETS.scan.slice();
    const cap = Number(capSlider.value);
    capValue.textContent = String(cap);
    snapshots = simulateAll(seq, cap);
    cursor = 0;
    renderSim();
  };

  presetSelect.addEventListener('change', () => {
    const val = presetSelect.value;
    if (PRESETS[val]) {
      seqInput.value = PRESETS[val].join(', ');
      rebuild();
    }
  });
  capSlider.addEventListener('input', rebuild);
  seqInput.addEventListener('change', () => { presetSelect.value = 'custom'; rebuild(); });
  btnStepBack.addEventListener('click', () => { stopPlay(); if (cursor > 0) { cursor--; renderSim(); } });
  btnStepFwd.addEventListener('click', () => { stopPlay(); if (cursor < snapshots.length - 1) { cursor++; renderSim(); } });
  btnReset.addEventListener('click', () => { stopPlay(); cursor = 0; renderSim(); });
  btnPlay.addEventListener('click', () => {
    if (timer) { stopPlay(); return; }
    if (cursor >= snapshots.length - 1) cursor = 0;
    btnPlay.textContent = 'Pause ❚❚';
    timer = setInterval(() => {
      if (cursor < snapshots.length - 1) { cursor++; renderSim(); }
      else stopPlay();
    }, 520);
  });

  seqInput.value = PRESETS.scan.join(', ');
  rebuild();

  // Chart tabs
  const img = document.getElementById('activeChartImg');
  const capEl = document.getElementById('activeChartCaption');
  document.querySelectorAll('.tab[data-chart]').forEach((btn) => {
    btn.addEventListener('click', () => {
      document.querySelectorAll('.tab[data-chart]').forEach((b) => b.classList.remove('active'));
      btn.classList.add('active');
      img.src = `./charts/${btn.getAttribute('data-chart')}`;
      capEl.textContent = btn.getAttribute('data-caption');
    });
  });

  // Real CSV tables from docs/data.js
  const data = window.BENCH_DATA;
  const threadWrap = document.getElementById('threadTableWrap');
  const sweepWrap = document.getElementById('sweepTableWrap');
  const tblTrace = document.getElementById('tblTrace');
  const tblCap = document.getElementById('tblCap');

  if (data && data.threads && threadWrap) {
    const rows = data.threads.map((r) => `
      <tr class="${r.policy === 'SIEVE' ? 'highlight' : ''}">
        <td>${r.policy}</td>
        <td>${r.threads}</td>
        <td>${(Number(r.ops_per_sec) / 1e6).toFixed(2)} M/s</td>
        <td>${Number(r.p50_us).toFixed(2)} µs</td>
        <td>${Number(r.p95_us).toFixed(2)} µs</td>
        <td>${Number(r.p99_us).toFixed(2)} µs</td>
        <td>${(Number(r.hit_ratio) * 100).toFixed(2)}%</td>
      </tr>`).join('');
    threadWrap.innerHTML = `<table><thead><tr><th>Policy</th><th>Threads</th><th>Throughput</th><th>p50</th><th>p95</th><th>p99</th><th>Hit Ratio</th></tr></thead><tbody>${rows}</tbody></table>`;
  }

  const renderSweepTable = () => {
    if (!data || !data.sweep || !sweepWrap) return;
    const filtered = data.sweep
      .filter((r) => r.trace === tblTrace.value && r.capacity === tblCap.value)
      .sort((a, b) => Number(b.mean_hit_ratio) - Number(a.mean_hit_ratio));
    const rows = filtered.map((r) => `
      <tr class="${r.policy === 'SIEVE' ? 'highlight' : ''}">
        <td>${r.policy === 'Belady_OPT' ? 'Belady OPT (oracle)' : r.policy}</td>
        <td>${(Number(r.mean_hit_ratio) * 100).toFixed(2)}% ± ${(Number(r.ci95_hit_ratio) * 100).toFixed(2)}%</td>
        <td>${Number(r.mean_miss_ratio).toFixed(4)}</td>
        <td>${Number(r.mean_elapsed_ms).toFixed(2)} ms</td>
        <td>${r.seeds}</td>
      </tr>`).join('');
    sweepWrap.innerHTML = `<table><thead><tr><th>Policy</th><th>Mean Hit Ratio (95% CI)</th><th>Miss Ratio</th><th>Mean Elapsed</th><th>Seeds</th></tr></thead><tbody>${rows}</tbody></table>`;
  };
  if (tblTrace && tblCap) {
    tblTrace.addEventListener('change', renderSweepTable);
    tblCap.addEventListener('change', renderSweepTable);
    renderSweepTable();
  }
})();
