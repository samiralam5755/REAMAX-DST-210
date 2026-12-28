#!/usr/bin/env python3
"""Build REAMAX_Studio/pinout_db.js and REAMAX_Studio/REAMAX_Studio.html.

- Extracts all real component pinouts from aprecio/src/app/PinoutDb.cpp into
  REAMAX_Studio/pinout_db.js (0 B ESP32-C3 Flash cost).
- Generates REAMAX_Studio/REAMAX_Studio.html from dst210-wifi-portal/web/index.html
  with inline base64 logo.jpg + PC-only zoomable SVG Pinout Reference tab.
"""
import base64
import json
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PIN_CPP = os.path.join(ROOT, "aprecio", "src", "app", "PinoutDb.cpp")
WEB_HTML = os.path.join(ROOT, "dst210-wifi-portal", "web", "index.html")
LOGO_JPG = os.path.join(ROOT, "dst210-wifi-portal", "web", "logo.jpg")
OUT_DB = os.path.join(ROOT, "REAMAX_Studio", "pinout_db.js")
OUT_HTML = os.path.join(ROOT, "REAMAX_Studio", "REAMAX_Studio.html")


def extract_pinout_db():
    src = open(PIN_CPP, "r", encoding="utf-8").read()
    m_cat = re.search(r"CAT_NAME\[NCAT\]\s*=\s*\{([^}]+)\}", src)
    cats = re.findall(r'"([^"]*)"', m_cat.group(1))

    m_str = re.search(r"PIN_STR\[\]\s*=\s*\{([^}]+)\}", src)
    pin_str = re.findall(r'"([^"]*)"', m_str.group(1))

    m_idx = re.search(r"PIN_IDX\[\]\s*=\s*\{([^}]+)\}", src)
    pin_idx = [int(x) for x in re.findall(r"\d+", m_idx.group(1))]

    m_ent = re.search(r"ENTRIES\[\]\s*=\s*\{(.*?)\n\};", src, re.S)
    row_re = re.compile(
        r'\{\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+),\s*"([^"]*)",\s*"([^"]*)",\s*"([^"]*)"\s*\}'
    )
    entries = []
    for m in row_re.finditer(m_ent.group(1)):
        cat, pkg, sym, pcnt, pstart = map(int, m.groups()[:5])
        name, desc, spec = m.groups()[5:]
        pins = [pin_str[pin_idx[pstart + i]] for i in range(pcnt)]
        entries.append([cat, pkg, sym, name, desc, spec, pins])
    return {"cats": cats, "entries": entries}


PINOUT_TAB_BTN = '  <button class="tab" data-tab="pinouts">IC &amp; Board Pinouts</button>\n'

PINOUT_PANE_HTML = r"""
  <!-- PC-ONLY IC / MOSFET / DEV-BOARD PINOUT REFERENCE (0 B ESP32 Flash cost) -->
  <section class="pane" id="pane-pinouts">
    <div class="g2m">
      <div class="card">
        <div class="chead">
          <span class="ctitle">Component &amp; Board Pinout Library</span>
          <span class="pill cyan" id="poCountPill">—</span>
        </div>
        <div class="row">
          <input class="inp" id="poSearch" placeholder="Search NE555, CD4017, IRF540, ESP32, Nano, ATmega…" style="flex:1">
          <select class="inp" id="poCat">
            <option value="-1">All Categories</option>
          </select>
        </div>
        <div id="poList" style="max-height:520px;overflow:auto;display:grid;grid-template-columns:repeat(auto-fill,minmax(170px,1fr));gap:6px"></div>
      </div>

      <div class="card">
        <div class="chead">
          <div>
            <span class="ctitle" id="poTitle">Select a component</span>
            <div class="muted mono" id="poSub" style="font-size:11px">—</div>
          </div>
          <div class="row">
            <button class="btn sm" id="poZoomOut">−</button>
            <button class="btn sm" id="poZoomIn">+</button>
            <button class="btn sm pri" id="poSvgBtn">Export SVG</button>
          </div>
        </div>
        <div style="background:#04070D;border:1px solid var(--line);border-radius:10px;padding:10px;overflow:auto;display:flex;justify-content:center;align-items:center;min-height:300px">
          <div id="poSvgWrap" style="transform-origin:top center"></div>
        </div>
        <div style="max-height:190px;overflow:auto">
          <table class="tbl"><thead><tr><th>Pin #</th><th>Name</th><th>Side</th></tr></thead><tbody id="poPinsBody"></tbody></table>
        </div>
      </div>
    </div>
  </section>
"""

PINOUT_JS = r"""
<script src="pinout_db.js"></script>
<script>
(function(){
  const db = window.RMX_PINOUT_DB;
  if (!db) return;
  const $ = id => document.getElementById(id);
  const catSel = $('poCat'), searchInp = $('poSearch'), listEl = $('poList');
  let curItem = db.entries[0], zoom = 1;
  db.cats.forEach((c, i) => {
    const o = document.createElement('option'); o.value = i; o.textContent = c; catSel.appendChild(o);
  });

  function esc(s){ return String(s).replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;'); }
  function renderSvg(it) {
    const [cat, pkg, sym, name, desc, spec, pins] = it;
    const isVertBoard = (pkg === 7 || pkg === 6);
    const isSemi3 = (!isVertBoard && pins.length <= 4 && (pkg === 1 || pkg === 2 || pkg === 3 || pkg === 4 || pkg === 5));
    if (isSemi3) {
      const w = 380, h = 270;
      const bodyW = 150, bodyH = 92, bx = 42, by = 60;
      let g = `<rect x="${bx}" y="${by}" width="${bodyW}" height="${bodyH}" rx="${pkg===2?18:6}" fill="#142033" stroke="#00D2FF" stroke-width="2"/>`;
      if (pkg === 1 || pkg === 5) g += `<rect x="${bx+18}" y="${by-28}" width="${bodyW-36}" height="28" rx="4" fill="#2b3d54" stroke="#7D98B6"/><circle cx="${bx+bodyW/2}" cy="${by-14}" r="7" fill="#04070D" stroke="#7D98B6"/>`;
      g += `<text x="${bx+bodyW/2}" y="${by+42}" fill="#F2F7FF" font-size="18" font-weight="700" text-anchor="middle" font-family="monospace">${esc(name)}</text>`;
      g += `<text x="${bx+bodyW/2}" y="${by+62}" fill="#90a9c4" font-size="10" text-anchor="middle" font-family="monospace">${esc(spec)}</text>`;
      const sp = bodyW / (pins.length + 1);
      pins.forEach((p, i) => {
        const lx = bx + sp * (i + 1);
        g += `<line x1="${lx}" y1="${by+bodyH}" x2="${lx}" y2="${by+bodyH+44}" stroke="#cbd5e1" stroke-width="4"/>`;
        g += `<rect x="${lx-20}" y="${by+bodyH+48}" width="40" height="20" rx="5" fill="#0F1A2B" stroke="#00D2FF"/><text x="${lx}" y="${by+bodyH+62}" fill="#F2F7FF" font-size="11" font-weight="700" text-anchor="middle" font-family="monospace">${esc(p)}</text>`;
        g += `<text x="${lx}" y="${by+bodyH+84}" fill="#FFB020" font-size="10" text-anchor="middle" font-family="monospace">${i+1}</text>`;
      });
      // Right card schematic symbol hint
      const sx = 220, sy = 44, sw = 136, sh = 175;
      g += `<rect x="${sx}" y="${sy}" width="${sw}" height="${sh}" rx="8" fill="#0A1424" stroke="#22364F"/>`;
      g += `<text x="${sx+sw/2}" y="${sy+20}" fill="#00D2FF" font-size="11" font-weight="700" text-anchor="middle" font-family="monospace">${['PART','N-MOS','P-MOS','NPN','PNP','TRIAC','SCR','VREG','TL431'][sym]||'PART'}</text>`;
      const cx = sx + sw/2, cy = sy + 96;
      if (sym === 5) {
        g += `<line x1="${cx}" y1="${cy-42}" x2="${cx}" y2="${cy-16}" stroke="#F2F7FF" stroke-width="2"/><line x1="${cx}" y1="${cy+16}" x2="${cx}" y2="${cy+42}" stroke="#F2F7FF" stroke-width="2"/>`;
        g += `<line x1="${cx-20}" y1="${cy-16}" x2="${cx+20}" y2="${cy-16}" stroke="#F2F7FF" stroke-width="2"/><line x1="${cx-20}" y1="${cy+16}" x2="${cx+20}" y2="${cy+16}" stroke="#F2F7FF" stroke-width="2"/>`;
        g += `<polygon points="${cx-16},${cy-14} ${cx-2},${cy-14} ${cx-9},${cy+14}" fill="#00D2FF"/><polygon points="${cx+16},${cy+14} ${cx+2},${cy+14} ${cx+9},${cy-14}" fill="#22E58A"/>`;
        g += `<line x1="${cx-10}" y1="${cy+16}" x2="${cx-26}" y2="${cy+30}" stroke="#FFB020" stroke-width="2"/><line x1="${cx-26}" y1="${cy+30}" x2="${cx-44}" y2="${cy+30}" stroke="#FFB020" stroke-width="2"/>`;
        g += `<text x="${cx+10}" y="${cy-32}" fill="#F2F7FF" font-size="11" font-family="monospace">T2</text><text x="${cx+10}" y="${cy+44}" fill="#F2F7FF" font-size="11" font-family="monospace">T1</text><text x="${cx-52}" y="${cy+34}" fill="#FFB020" font-size="11" font-family="monospace">G</text>`;
      } else if (sym === 1 || sym === 2) {
        g += `<line x1="${cx-14}" y1="${cy-26}" x2="${cx-14}" y2="${cy+26}" stroke="#00D2FF" stroke-width="2.5"/><line x1="${cx-6}" y1="${cy-26}" x2="${cx-6}" y2="${cy+26}" stroke="#F2F7FF" stroke-width="2"/>`;
        g += `<line x1="${cx-6}" y1="${cy-18}" x2="${cx+18}" y2="${cy-18}" stroke="#F2F7FF" stroke-width="2"/><line x1="${cx+18}" y1="${cy-18}" x2="${cx+18}" y2="${cy-42}" stroke="#F2F7FF" stroke-width="2"/>`;
        g += `<line x1="${cx-6}" y1="${cy+18}" x2="${cx+18}" y2="${cy+18}" stroke="#F2F7FF" stroke-width="2"/><line x1="${cx+18}" y1="${cy+18}" x2="${cx+18}" y2="${cy+42}" stroke="#F2F7FF" stroke-width="2"/>`;
        g += `<line x1="${cx-14}" y1="${cy+18}" x2="${cx-42}" y2="${cy+18}" stroke="#FFB020" stroke-width="2"/>`;
        g += `<text x="${cx+24}" y="${cy-32}" fill="#22E58A" font-size="11" font-family="monospace">D</text><text x="${cx+24}" y="${cy+42}" fill="#F2F7FF" font-size="11" font-family="monospace">S</text><text x="${cx-52}" y="${cy+22}" fill="#FFB020" font-size="11" font-family="monospace">G</text>`;
      } else if (sym === 3 || sym === 4) {
        g += `<line x1="${cx-14}" y1="${cy-22}" x2="${cx-14}" y2="${cy+22}" stroke="#00D2FF" stroke-width="3"/><line x1="${cx-14}" y1="${cy}" x2="${cx-42}" y2="${cy}" stroke="#FFB020" stroke-width="2"/>`;
        g += `<line x1="${cx-14}" y1="${cy-10}" x2="${cx+18}" y2="${cy-34}" stroke="#F2F7FF" stroke-width="2"/><line x1="${cx-14}" y1="${cy+10}" x2="${cx+18}" y2="${cy+34}" stroke="#F2F7FF" stroke-width="2"/>`;
        g += `<text x="${cx+24}" y="${cy-30}" fill="#22E58A" font-size="11" font-family="monospace">C</text><text x="${cx+24}" y="${cy+40}" fill="#F2F7FF" font-size="11" font-family="monospace">E</text><text x="${cx-52}" y="${cy+4}" fill="#FFB020" font-size="11" font-family="monospace">B</text>`;
      } else {
        g += `<rect x="${cx-26}" y="${cy-22}" width="52" height="44" rx="5" fill="#142033" stroke="#00D2FF" stroke-width="2"/><text x="${cx}" y="${cy+4}" fill="#F2F7FF" font-size="12" text-anchor="middle" font-family="monospace">${esc(name.slice(0,6))}</text>`;
      }
      return `<svg xmlns="http://www.w3.org/2000/svg" width="${w}" height="${h}" viewBox="0 0 ${w} ${h}">${g}</svg>`;
    }

    const half = Math.ceil(pins.length / 2);
    const left = pins.slice(0, half);
    const right = isVertBoard ? pins.slice(half) : pins.slice(half).reverse();
    const rows = Math.max(left.length, right.length);
    const rowH = 22, topPad = isVertBoard ? 60 : 46, botPad = isVertBoard ? 40 : 28;
    const bodyW = isVertBoard ? 148 : 168;
    const h = topPad + rows * rowH + botPad, w = 440, bx = (w - bodyW) / 2;
    let g = `<rect x="${bx}" y="${topPad-12}" width="${bodyW}" height="${rows*rowH+24}" rx="${isVertBoard?10:6}" fill="${isVertBoard?'#0E261E':'#142033'}" stroke="${isVertBoard?'#22E58A':'#00D2FF'}" stroke-width="2"/>`;
    if (!isVertBoard) {
      g += `<path d="M ${w/2-14} ${topPad-12} A 14 12 0 0 0 ${w/2+14} ${topPad-12}" fill="#04070D" stroke="#00D2FF" stroke-width="2"/>`;
    } else {
      const topTxt = /ANT Top/i.test(spec) ? 'PCB ANT' : 'USB';
      g += `<rect x="${w/2-28}" y="${topPad-26}" width="56" height="18" rx="4" fill="#3b4d63" stroke="#cbd5e1"/><text x="${w/2}" y="${topPad-13}" fill="#F2F7FF" font-size="9" font-weight="700" text-anchor="middle" font-family="monospace">${topTxt}</text>`;
      if (/USB.*Top/i.test(spec) && !/ANT Top/i.test(spec)) {
        g += `<rect x="${w/2-24}" y="${topPad+rows*rowH+1}" width="48" height="14" rx="2" fill="#4a1620" stroke="#FF5A6E"/><text x="${w/2}" y="${topPad+rows*rowH+11}" fill="#FF5A6E" font-size="8" font-weight="700" text-anchor="middle" font-family="monospace">ANT</text>`;
      }
    }
    g += `<text x="${w/2}" y="${topPad+rows*rowH/2-4}" fill="#F2F7FF" font-size="14" font-weight="700" text-anchor="middle" font-family="monospace">${esc(name)}</text>`;
    g += `<text x="${w/2}" y="${topPad+rows*rowH/2+14}" fill="#8eb4d6" font-size="10" text-anchor="middle" font-family="monospace">${esc(desc)}</text>`;

    let rnum = 0;
    const realNum = [];
    pins.forEach((p, idx) => { if (p) { rnum++; realNum[idx] = rnum; } else realNum[idx] = ''; });

    left.forEach((p, i) => {
      if (!p) return;
      const y = topPad + i * rowH + rowH / 2;
      g += `<rect x="${bx-14}" y="${y-4}" width="14" height="8" rx="1" fill="#FFB020"/>`;
      g += `<text x="${bx-20}" y="${y+4}" fill="#F2F7FF" font-size="11" text-anchor="end" font-family="monospace">${realNum[i]} · ${esc(p)}</text>`;
    });
    right.forEach((p, i) => {
      if (!p) return;
      const origIdx = isVertBoard ? (half + i) : (pins.length - 1 - i);
      const y = topPad + i * rowH + rowH / 2;
      g += `<rect x="${bx+bodyW}" y="${y-4}" width="14" height="8" rx="1" fill="#FFB020"/>`;
      g += `<text x="${bx+bodyW+20}" y="${y+4}" fill="#F2F7FF" font-size="11" text-anchor="start" font-family="monospace">${esc(p)} · ${realNum[origIdx]}</text>`;
    });
    return `<svg xmlns="http://www.w3.org/2000/svg" width="${w}" height="${h}" viewBox="0 0 ${w} ${h}">${g}</svg>`;
  }

  function selectItem(it) {
    curItem = it;
    const [cat, pkg, sym, name, desc, spec, pins] = it;
    $('poTitle').textContent = name;
    $('poSub').textContent = `${db.cats[cat]} · ${desc} · ${spec}`;
    $('poSvgWrap').innerHTML = renderSvg(it);
    $('poSvgWrap').style.transform = `scale(${zoom})`;
    const tb = $('poPinsBody'); tb.innerHTML = '';
    const half = Math.ceil(pins.length / 2);
    let r = 0;
    pins.forEach((p, i) => {
      if (!p) return;
      r++;
      const tr = document.createElement('tr');
      tr.innerHTML = `<td class="brass">${r}</td><td><b>${esc(p)}</b></td><td class="muted">${i<half?'Left':'Right'}</td>`;
      tb.appendChild(tr);
    });
  }

  function renderList() {
    const q = searchInp.value.trim().toLowerCase(), cf = parseInt(catSel.value, 10);
    const filt = db.entries.filter(it => (cf < 0 || it[0] === cf) && (!q || it[3].toLowerCase().includes(q) || it[4].toLowerCase().includes(q) || it[5].toLowerCase().includes(q)));
    $('poCountPill').textContent = `${filt.length} / ${db.entries.length}`;
    listEl.innerHTML = '';
    filt.slice(0, 220).forEach(it => {
      const b = document.createElement('button');
      b.className = 'btn sm';
      b.style.cssText = 'text-align:left;justify-content:flex-start;flex-direction:column;align-items:flex-start;gap:1px;padding:6px 8px';
      b.innerHTML = `<b style="color:var(--cyan)">${esc(it[3])}</b><small class="muted" style="font-size:10px">${esc(it[4])}</small>`;
      b.onclick = () => selectItem(it);
      listEl.appendChild(b);
    });
  }

  searchInp.oninput = renderList;
  catSel.onchange = renderList;
  $('poZoomIn').onclick = () => { zoom = Math.min(2.2, zoom + 0.15); $('poSvgWrap').style.transform = `scale(${zoom})`; };
  $('poZoomOut').onclick = () => { zoom = Math.max(0.6, zoom - 0.15); $('poSvgWrap').style.transform = `scale(${zoom})`; };
  $('poSvgBtn').onclick = () => {
    const svg = $('poSvgWrap').innerHTML;
    const a = document.createElement('a');
    a.href = URL.createObjectURL(new Blob([svg], { type: 'image/svg+xml' }));
    a.download = `REAMAX-pinout-${curItem[3].replace(/[^a-z0-9]/gi,'_')}.svg`;
    a.click();
  };
  renderList();
  if (curItem) selectItem(curItem);
})();
</script>
"""


def main():
    db = extract_pinout_db()
    with open(OUT_DB, "w", encoding="utf-8") as f:
        f.write("window.RMX_PINOUT_DB = " + json.dumps(db, separators=(",", ":")) + ";\n")
    print(f"Generated {OUT_DB}: {len(db['entries'])} components ({os.path.getsize(OUT_DB):,} B)")

    b64 = base64.b64encode(open(LOGO_JPG, "rb").read()).decode()
    html = open(WEB_HTML, "r", encoding="utf-8").read().replace("/logo.jpg", "data:image/jpeg;base64," + b64)
    # Windows Studio desktop bridge: lets Wi-Fi host connect cleanly from 127.0.0.1 .exe AND shows real COM ports!
    STUDIO_BAR_HTML = """
<div id="winStudioBar" style="background:#0B1526;border-bottom:1px solid #1E3350;padding:5px 14px;display:flex;align-items:center;gap:8px;flex-wrap:wrap;font-size:11.5px">
  <span style="color:#00D2FF;font-weight:700;letter-spacing:.3px">REAMAX&trade; Windows Desktop</span>
  <span style="color:#8CA4BF">Wi-Fi Host:</span>
  <input class="inp mono" id="winWifiHost" value="192.168.4.1" style="width:130px;padding:3px 7px">
  <button class="btn sm pri" id="winWifiConnBtn">Connect Wi-Fi</button>
  <span class="pill" id="winComHint">USB: scanning…</span>
  <span class="muted" style="margin-left:auto;font-size:10.5px">Dual Mode: Wi-Fi + USB COM &nbsp;|&nbsp; Standalone ESP32-C3 Web Portal (192.168.4.1) still works independently</span>
</div>
"""
    STUDIO_BRIDGE_JS = """
<script>
(function(){
  const $ = id => document.getElementById(id);
  const hostInp = $('winWifiHost');
  const saved = localStorage.getItem('rmx_win_host');
  if (saved && hostInp) hostInp.value = saved;
  async function syncPorts() {
    try {
      const r = await fetch('/__studio/ports', { cache: 'no-store' });
      const d = await r.json();
      const el = $('winComHint');
      if (el && d.ports) el.textContent = d.ports.length ? 'USB Ports: ' + d.ports.map(p => p.port).join(', ') : 'USB Ports: none';
    } catch {}
  }
  async function connectWifiHost() {
    const host = (hostInp.value || '192.168.4.1').trim().replace(/^https?:\\/\\//, '').split('/')[0];
    localStorage.setItem('rmx_win_host', host);
    try { await fetch('/__studio/set_wifi?host=' + encodeURIComponent(host)); } catch {}
    const pin = localStorage.getItem('dst210_pin') || '';
    const wsUrl = 'ws://' + host + ':81/' + (pin ? '?pin=' + encodeURIComponent(pin) : '');
    if (typeof window.__rmxOpenWs === 'function') window.__rmxOpenWs(wsUrl);
  }
  if ($('winWifiConnBtn')) $('winWifiConnBtn').onclick = connectWifiHost;
  setInterval(() => { fetch('/__studio/ping').catch(() => {}); }, 3500);
  syncPorts(); setInterval(syncPorts, 5000);
  fetch('/__studio/ping').catch(() => {});
})();
</script>
"""
    html = html.replace('function openWs(url) {', 'window.__rmxOpenWs = openWs;\nfunction openWs(url) {', 1)
    html = html.replace(
        "<nav class=\"tabs\">",
        STUDIO_BAR_HTML + '\n<nav class="tabs">',
        1,
    )
    html = html.replace(
        "isWsOpen() ? closeWs() : (IS_LOCAL_HOST ? toast('For Wi-Fi open http://192.168.4.1 — or click USB COM!') : openWs(wsBase()));",
        "isWsOpen() ? closeWs() : (document.getElementById('winWifiConnBtn') ? document.getElementById('winWifiConnBtn').click() : openWs(wsBase()));",
    )
    html = html.replace(
        '  <button class="tab" data-tab="system">System &amp; Theme</button>',
        PINOUT_TAB_BTN + '  <button class="tab" data-tab="system">System &amp; Theme</button>',
    )
    html = html.replace(
        '  <!-- SYSTEM & THEME -->',
        PINOUT_PANE_HTML + '\n  <!-- SYSTEM & THEME -->',
    )
    html = html.replace("</body>", STUDIO_BRIDGE_JS + "\n" + PINOUT_JS + "\n</body>")
    with open(OUT_HTML, "w", encoding="utf-8") as f:
        f.write(html)
    print(f"Generated {OUT_HTML}: {len(html):,} B")


if __name__ == "__main__":
    main()
