/* ===================== PLUGIN RUNTIME v2 & DSP STUDIO ===================== */
(() => {
  const $ = (id) => document.getElementById(id);
  const tabEl = $("tab-plugins");
  if (!tabEl) return;

  let dataState = null;
  let currentModalPluginId = "";
  let dspPushTimer = null;
  let dspBusy = false;

  const DSP_PRESETS = [
    { id: "studio", label: "Studio Hi-Fi" },
    { id: "bass_punch", label: "Deep Bass" },
    { id: "club", label: "Club Bass" },
    { id: "vocal_clarity", label: "Vocal / Кино" },
    { id: "night", label: "Ночной" },
    { id: "stock", label: "Без коррекции" },
    { id: "custom", label: "Свой профиль" }
  ];

  async function reqJson(url, method = "GET", body = null) {
    const opts = { method, headers: {} };
    if (body !== null) {
      opts.headers["Content-Type"] = "application/json";
      opts.body = JSON.stringify(body);
    }
    const r = await fetch(url, opts);
    const txt = await r.text();
    let j = {};
    try { j = txt ? JSON.parse(txt) : {}; } catch { j = {}; }
    if (!r.ok || j.ok === false) {
      throw new Error(j.error || ("HTTP " + r.status));
    }
    return j;
  }

  function toast(msg, isErr = false) {
    if (typeof window.showToast === "function") {
      window.showToast(msg, isErr);
      return;
    }
    const el = $("toast");
    if (!el) return;
    el.textContent = msg;
    el.className = "toast show" + (isErr ? " err" : "");
    clearTimeout(toast._t);
    toast._t = setTimeout(() => { el.className = "toast"; }, 3000);
  }

  function fmtVal(val, unit) {
    const num = Number(val || 0);
    if (unit === "дБ") return (num > 0 ? "+" : "") + num.toFixed(1) + " дБ";
    if (unit === "%") return Math.round(num) + "%";
    if (unit === "Гц") return Math.round(num) + " Гц";
    return String(val);
  }

  function renderDspCurveSvg(svg, curve) {
    if (!svg) return;
    svg.replaceChildren();
    const ns = "http://www.w3.org/2000/svg";
    const W = 560, H = 155, padL = 34, padR = 12, padT = 14, padB = 22;
    const plotW = W - padL - padR;
    const plotH = H - padT - padB;
    const yMin = -18, yMax = 14;
    const yForDb = (db) => padT + ((yMax - Math.max(yMin, Math.min(yMax, db))) / (yMax - yMin)) * plotH;

    // dB horizontal grid lines
    for (const db of [12, 6, 0, -6, -12]) {
      const y = yForDb(db);
      const line = document.createElementNS(ns, "line");
      line.setAttribute("x1", String(padL));
      line.setAttribute("x2", String(W - padR));
      line.setAttribute("y1", y.toFixed(1));
      line.setAttribute("y2", y.toFixed(1));
      line.setAttribute("stroke", db === 0 ? "rgba(255,255,255,0.28)" : "rgba(255,255,255,0.08)");
      if (db === 0) line.setAttribute("stroke-dasharray", "4 4");
      svg.appendChild(line);

      const lbl = document.createElementNS(ns, "text");
      lbl.setAttribute("x", String(padL - 5));
      lbl.setAttribute("y", (y + 3).toFixed(1));
      lbl.setAttribute("text-anchor", "end");
      lbl.setAttribute("fill", "rgba(148,163,184,0.85)");
      lbl.setAttribute("font-size", "9.5");
      lbl.textContent = (db > 0 ? "+" : "") + db;
      svg.appendChild(lbl);
    }

    // Frequency vertical guides (20..20000 log10)
    const freqGuides = [
      [30, "30"], [100, "100"], [300, "300"], [1000, "1k"], [3000, "3k"], [10000, "10k"], [20000, "20k"]
    ];
    for (const [hz, txt] of freqGuides) {
      const t = Math.log10(hz / 20) / Math.log10(1000);
      const x = padL + t * plotW;
      const vline = document.createElementNS(ns, "line");
      vline.setAttribute("x1", x.toFixed(1));
      vline.setAttribute("x2", x.toFixed(1));
      vline.setAttribute("y1", String(padT));
      vline.setAttribute("y2", String(H - padB));
      vline.setAttribute("stroke", "rgba(255,255,255,0.06)");
      svg.appendChild(vline);

      const flbl = document.createElementNS(ns, "text");
      flbl.setAttribute("x", x.toFixed(1));
      flbl.setAttribute("y", String(H - 6));
      flbl.setAttribute("text-anchor", "middle");
      flbl.setAttribute("fill", "rgba(148,163,184,0.85)");
      flbl.setAttribute("font-size", "9.5");
      flbl.textContent = txt;
      svg.appendChild(flbl);
    }

    if (!curve || !Array.isArray(curve.totalDb) || curve.totalDb.length < 2) return;

    const traces = [
      { key: "hwWooferDb", color: "#10d281", width: 1.5, dash: "4 3" },
      { key: "hwTweeterDb", color: "#a855f7", width: 1.5, dash: "4 3" },
      { key: "swDb", color: "#38bdf8", width: 2.0, dash: "" },
      { key: "totalDb", color: "#e8c686", width: 2.8, dash: "" }
    ];

    for (const tr of traces) {
      const arr = curve[tr.key];
      if (!Array.isArray(arr) || arr.length < 2) continue;
      const pts = arr.map((g, i) => {
        const x = padL + (i / (arr.length - 1)) * plotW;
        const y = yForDb(g);
        return `${x.toFixed(1)},${y.toFixed(1)}`;
      }).join(" ");

      if (tr.key === "totalDb") {
        const area = document.createElementNS(ns, "polygon");
        const y0 = yForDb(0).toFixed(1);
        area.setAttribute("points", `${padL},${y0} ${pts} ${padL + plotW},${y0}`);
        area.setAttribute("fill", "rgba(232,198,134,0.12)");
        svg.appendChild(area);
      }

      const poly = document.createElementNS(ns, "polyline");
      poly.setAttribute("points", pts);
      poly.setAttribute("fill", "none");
      poly.setAttribute("stroke", tr.color);
      poly.setAttribute("stroke-width", String(tr.width));
      poly.setAttribute("stroke-linejoin", "round");
      poly.setAttribute("stroke-linecap", "round");
      if (tr.dash) poly.setAttribute("stroke-dasharray", tr.dash);
      svg.appendChild(poly);
    }
  }

  function updateDspPluginInPlace(newPlugin) {
    if (!dataState || !Array.isArray(dataState.plugins) || !newPlugin) return;
    const idx = dataState.plugins.findIndex((p) => p.id === newPlugin.id);
    if (idx >= 0) dataState.plugins[idx] = newPlugin;
    dataState.enabledCount = dataState.plugins.filter((p) => p.enabled).length;
    updateHeaderStats();
  }

  function updateHeaderStats() {
    if (!dataState) return;
    const plist = Array.isArray(dataState.plugins) ? dataState.plugins : [];
    const enabledCnt = plist.filter((p) => p.enabled).length;
    if ($("plStatsLine")) {
      $("plStatsLine").textContent =
        `Активных модулей: ${enabledCnt} из ${plist.length} · Системная шина OpenStation v2`;
    }
    const dsp = plist.find((p) => p.id === "dsp");
    const badge = $("plDspQuickBadge");
    if (badge && dsp) {
      const rt = dsp.runtime || {};
      badge.className = "badge " + (dsp.enabled ? "ok" : "");
      badge.textContent = dsp.enabled
        ? `DSP: ${dsp.settings?.preset || "studio"}${rt.hwActive ? " · HW+SW" : ""}`
        : "DSP: Байпас";
    }
  }

  function collectDspSettingsFromDom(root) {
    const s = {};
    root.querySelectorAll("[data-dsp-key]").forEach((el) => {
      const k = el.dataset.dspKey;
      if (el.type === "checkbox") s[k] = Boolean(el.checked);
      else if (el.dataset.dspInt === "1") s[k] = Math.round(Number(el.value || 0));
      else s[k] = Number(el.value || 0);
    });
    const activePreset = root.querySelector(".dsp-presets-bar .seg.active");
    if (activePreset) s.preset = activePreset.dataset.dspPreset || "custom";
    return s;
  }

  function syncDspDomValues(card, pl) {
    const s = pl.settings || {};
    const rt = pl.runtime || {};
    card.classList.toggle("enabled", Boolean(pl.enabled));
    card.classList.toggle("bypassed", !pl.enabled);

    const sw = card.querySelector(".js-dsp-enable");
    if (sw) sw.checked = Boolean(pl.enabled);

    card.querySelectorAll(".dsp-presets-bar .seg").forEach((b) => {
      b.classList.toggle("active", b.dataset.dspPreset === (s.preset || "studio"));
    });

    card.querySelectorAll("[data-dsp-key]").forEach((el) => {
      const k = el.dataset.dspKey;
      if (!(k in s)) return;
      if (el.type === "checkbox") {
        el.checked = Boolean(s[k]);
      } else if (document.activeElement !== el) {
        el.value = String(s[k]);
      }
      const out = card.querySelector(`[data-dsp-out="${k}"]`);
      if (out) out.textContent = fmtVal(el.value, el.dataset.dspUnit || "");
    });

    const swBadge = card.querySelector(".js-dsp-sw-tag");
    if (swBadge) {
      swBadge.textContent = "Android: " + (rt.androidBackend || "Ожидание");
      swBadge.className = "pl-tag " + (pl.enabled ? "ok" : "");
    }
    const hwBadge = card.querySelector(".js-dsp-hw-tag");
    if (hwBadge) {
      if (!rt.hwSupported) {
        hwBadge.textContent = "Амп SY6045S: не обнаружен (SW-режим)";
        hwBadge.className = "pl-tag";
      } else if (!pl.enabled || !s.hwDsp || s.preset === "stock") {
        hwBadge.textContent = "SY6045S I2C: Байпас";
        hwBadge.className = "pl-tag";
      } else if (rt.hwVerified) {
        hwBadge.textContent = "SY6045S 2-002a/2b: Подтверждён";
        hwBadge.className = "pl-tag ok";
      } else {
        hwBadge.textContent = "SY6045S: " + (rt.hwError || rt.hwStatus || "ошибка");
        hwBadge.className = "pl-tag warn";
      }
    }
    const drcBadge = card.querySelector(".js-dsp-drc-tag");
    if (drcBadge) {
      const bothDrc = rt.wooferDrc !== false && rt.tweetersDrc !== false;
      drcBadge.textContent = bothDrc ? "HW Лимитер DRC: Защита ВКЛ" : "HW Лимитер DRC: ВЫКЛ";
      drcBadge.className = "pl-tag " + (bothDrc ? "ok" : "err");
    }

    const tele = card.querySelector(".js-dsp-telemetry");
    if (tele) {
      const ap = rt.androidPayload || {};
      const mbcInfo = ap.mbcEnabled
        ? `3-полосный MBC активен (пороги -14..-27 дБFS)`
        : "MBC компрессор в байпасе";
      const limInfo = ap.limiter
        ? `Лимитер ${Number(ap.limiter.thresholdDb ?? -0.5).toFixed(1)} дБ (×${Math.round(ap.limiter.ratio || 4)})`
        : "Лимитер по умолчанию";
      tele.textContent = `${mbcInfo} · ${limInfo} · Статус НЧ EQ: ${rt.wooferEq ? "ВКЛ" : "ВЫКЛ"} / ВЧ EQ: ${rt.tweetersEq ? "ВКЛ" : "ВЫКЛ"}`;
    }

    renderDspCurveSvg(card.querySelector(".dsp-svg"), rt.curve);
  }

  function buildDspStudioCard(pl) {
    const s = pl.settings || {};
    const card = document.createElement("div");
    card.className = "pl-card dsp-studio-card" + (pl.enabled ? " enabled" : " bypassed");
    card.dataset.pluginId = "dsp";

    const slider = (key, label, min, max, step, unit, isInt = false) => `
      <div class="dsp-row">
        <label><span>${label}</span><output data-dsp-out="${key}">${fmtVal(s[key] ?? 0, unit)}</output></label>
        <input type="range" data-dsp-key="${key}" data-dsp-unit="${unit}" data-dsp-int="${isInt ? "1" : "0"}"
               min="${min}" max="${max}" step="${step}" value="${s[key] ?? 0}" />
      </div>`;

    const toggle = (key, label) => `
      <div class="form-row toggle-row" style="margin-bottom:8px;">
        <label style="font-size:0.82rem;">${label}</label>
        <input type="checkbox" data-dsp-key="${key}" ${s[key] ? "checked" : ""} />
      </div>`;

    card.innerHTML = `
      <div class="pl-card-head">
        <div class="pl-card-id">
          <div class="pl-ico"><img class="pl-ico-img" src="${(pl.icon && pl.icon.startsWith("/")) ? pl.icon : "/sprites/dsp.svg"}" alt="" aria-hidden="true" /></div>
          <div>
            <div class="pl-name">${pl.name || "DSP Audio Studio"}</div>
            <div class="pl-meta">v${pl.version || "2.0.0"} · Встроенный системный модуль</div>
          </div>
        </div>
        <div style="display:flex; align-items:center; gap:10px;">
          <span class="hint" style="margin:0;">${pl.enabled ? "Активен" : "Байпас"}</span>
          <label class="pl-switch" title="Включить / обойти DSP-обработку (A/B тест)">
            <input type="checkbox" class="js-dsp-enable" ${pl.enabled ? "checked" : ""} />
            <span class="pl-slider"></span>
          </label>
        </div>
      </div>

      <p class="pl-desc">${pl.description || ""}</p>

      <div class="pl-tags">
        <span class="pl-tag js-dsp-sw-tag">Android DSP</span>
        <span class="pl-tag js-dsp-hw-tag">SY6045S I2C</span>
        <span class="pl-tag js-dsp-drc-tag">DRC</span>
        <span class="pl-tag tool">Голос: «Алиса, включи ночной режим DSP»</span>
      </div>

      <div class="dsp-body">
        <div class="dsp-curve-panel">
          <div class="dsp-curve-head">
            <strong style="font-size:0.84rem; color:#f8fafc;">Расчётная АЧХ (20 Гц — 20 кГц)</strong>
            <div class="dsp-legend">
              <span><i class="dsp-dot" style="background:#e8c686;"></i>Итоговая</span>
              <span><i class="dsp-dot" style="background:#38bdf8;"></i>Android SW</span>
              <span><i class="dsp-dot" style="background:#10d281;"></i>НЧ Woofer</span>
              <span><i class="dsp-dot" style="background:#a855f7;"></i>СЧ/ВЧ Tweeters</span>
            </div>
          </div>
          <svg class="dsp-svg" viewBox="0 0 560 155" role="img" aria-label="Частотная характеристика DSP"></svg>
        </div>

        <div style="margin-top:12px;">
          <div class="dsp-presets-bar">
            ${DSP_PRESETS.map((p) => `<button type="button" class="seg${(s.preset || "studio") === p.id ? " active" : ""}" data-dsp-preset="${p.id}">${p.label}</button>`).join("")}
          </div>
        </div>

        <div class="dsp-cols" style="margin-top:12px;">
          <div class="dsp-subcard">
            <h3>Психоакустика и динамика (Android Global)</h3>
            ${slider("preGainDb", "Входной гейн (Pre-Gain)", -6, 6, 0.5, "дБ")}
            ${slider("subBassDb", "Глубина баса (60 Гц)", -6, 8, 0.5, "дБ")}
            ${slider("warmthDb", "Теплота мидбаса (110–320 Гц)", -6, 6, 0.5, "дБ")}
            ${slider("presenceDb", "Читаемость речи (1.8 кГц)", -6, 6, 0.5, "дБ")}
            ${slider("trebleAirDb", "Воздух ВЧ (13.5 кГц)", -6, 6, 0.5, "дБ")}
            ${slider("loudnessPct", "Тонкомпенсация (Loudness)", 0, 100, 5, "%", true)}
            ${slider("compAmountPct", "Компрессор 3-полосный (MBC)", 0, 100, 5, "%", true)}
            ${slider("limiterCeilingDb", "Порог брикволл-лимитера", -6, 0, 0.5, "дБ")}
          </div>

          <div class="dsp-subcard">
            <h3>Аппаратный DSP усилителей (SY6045S 48 кГц)</h3>
            ${toggle("hwDsp", "Аппаратные IIR-фильтры SY6045S")}
            ${slider("subsonicHz", "Срез инфранизких (Subsonic ФВЧ)", 25, 90, 1, "Гц", true)}
            ${toggle("notch120", "Режектор 120 Гц (резонанс корпуса)")}
            ${toggle("phaseApf", "Фазовая коррекция 260 Гц (APF)")}
            ${toggle("hwEqSwitch", "Штатный EQ кроссовера (ALSA)")}
            ${toggle("hwLimiter", "Защитный лимитер динамиков (DRC)")}
            <div class="dsp-telemetry-box js-dsp-telemetry">Инициализация телеметрии DSP...</div>
          </div>
        </div>
      </div>

      <div class="pl-card-foot">
        <div class="btn-row" style="margin-top:0;">
          <button type="button" class="btn btn-sm js-dsp-act" data-dsp-act="reset_studio"><img class="sp-ico" src="/sprites/undo.svg" alt="" aria-hidden="true" /> Сбросить в Studio</button>
          <button type="button" class="btn btn-sm js-dsp-act" data-dsp-act="verify_hw"><img class="sp-ico" src="/sprites/search.svg" alt="" aria-hidden="true" /> Проверить I2C</button>
        </div>
        <span class="hint" style="margin:0;">Применяется в реальном времени</span>
      </div>
    `;

    syncDspDomValues(card, pl);

    const pushDspSettings = async (overrideSettings = null, quiet = false) => {
      if (dspBusy) return;
      dspBusy = true;
      try {
        const payload = overrideSettings || collectDspSettingsFromDom(card);
        const res = await reqJson("/api/plugins/settings", "POST", { id: "dsp", settings: payload });
        if (res.plugin) {
          updateDspPluginInPlace(res.plugin);
          syncDspDomValues(card, res.plugin);
        }
        if (!quiet) toast("Параметры DSP применены");
      } catch (err) {
        toast("Ошибка DSP: " + err.message, true);
      } finally {
        dspBusy = false;
      }
    };

    card.querySelector(".js-dsp-enable")?.addEventListener("change", async (e) => {
      const next = Boolean(e.target.checked);
      e.target.disabled = true;
      try {
        const res = await reqJson("/api/plugins/toggle", "POST", { id: "dsp", enabled: next });
        if (res.plugin) {
          updateDspPluginInPlace(res.plugin);
          syncDspDomValues(card, res.plugin);
        }
        toast(next ? "DSP процессор включён" : "DSP в режиме байпаса (чистый тракт)");
      } catch (err) {
        e.target.checked = !next;
        toast(err.message, true);
      } finally {
        e.target.disabled = false;
      }
    });

    card.querySelectorAll(".dsp-presets-bar .seg").forEach((btn) => {
      btn.addEventListener("click", async () => {
        const preset = btn.dataset.dspPreset;
        if (!preset) return;
        if (!card.querySelector(".js-dsp-enable")?.checked) {
          await reqJson("/api/plugins/toggle", "POST", { id: "dsp", enabled: true });
        }
        try {
          const res = await reqJson("/api/plugins/action", "POST", {
            id: "dsp",
            actionId: "set_preset",
            args: { preset }
          });
          if (res.plugin) {
            updateDspPluginInPlace(res.plugin);
            syncDspDomValues(card, res.plugin);
          }
          toast("Профиль DSP: " + btn.textContent);
        } catch (err) {
          toast("Ошибка профиля DSP: " + err.message, true);
        }
      });
    });

    card.querySelectorAll('input[type="range"][data-dsp-key]').forEach((el) => {
      el.addEventListener("input", () => {
        const out = card.querySelector(`[data-dsp-out="${el.dataset.dspKey}"]`);
        if (out) out.textContent = fmtVal(el.value, el.dataset.dspUnit || "");
        card.querySelectorAll(".dsp-presets-bar .seg").forEach((b) => {
          b.classList.toggle("active", b.dataset.dspPreset === "custom");
        });
        clearTimeout(dspPushTimer);
        dspPushTimer = setTimeout(() => {
          const sNow = collectDspSettingsFromDom(card);
          sNow.preset = "custom";
          pushDspSettings(sNow, true);
        }, 120);
      });
    });

    card.querySelectorAll('input[type="checkbox"][data-dsp-key]').forEach((el) => {
      el.addEventListener("change", () => {
        if (el.dataset.dspKey === "hwLimiter" && !el.checked) {
          if (!confirm("Отключение аппаратного DRC-лимитера снимает защиту динамиков от перегрузки на высокой громкости. Продолжить?")) {
            el.checked = true;
            return;
          }
        }
        pushDspSettings(null, false);
      });
    });

    card.querySelectorAll(".js-dsp-act").forEach((btn) => {
      btn.addEventListener("click", async () => {
        const actionId = btn.dataset.dspAct;
        btn.disabled = true;
        try {
          const res = await reqJson("/api/plugins/action", "POST", { id: "dsp", actionId, args: {} });
          if (res.plugin) {
            updateDspPluginInPlace(res.plugin);
            syncDspDomValues(card, res.plugin);
          }
          if (actionId === "verify_hw") {
            toast(res.hwVerified ? "SY6045S регистры проверены и совпадают" : (res.hwSupported ? "Обнаружено расхождение регистров" : "I2C усилитель не найден"));
          } else {
            toast("DSP сброшен в профиль Studio Hi-Fi");
          }
        } catch (err) {
          toast(err.message, true);
        } finally {
          btn.disabled = false;
        }
      });
    });

    return card;
  }

  function buildGenericPluginCard(item) {
    const card = document.createElement("div");
    card.className = "pl-card" + (item.enabled ? " enabled" : "");
    card.innerHTML = `
      <div class="pl-card-head">
        <div class="pl-card-id">
          <div class="pl-ico"><img class="pl-ico-img" src="${(item.icon && item.icon.startsWith("/")) ? item.icon : "/sprites/plugin.svg"}" alt="" aria-hidden="true" /></div>
          <div>
            <div class="pl-name">${item.name || item.id}</div>
            <div class="pl-meta">v${item.version || "1.0.0"} · ${item.category || "Локальный модуль"}</div>
          </div>
        </div>
        <label class="pl-switch" title="Включить / выключить модуль">
          <input type="checkbox" class="js-pl-toggle" ${item.enabled ? "checked" : ""} />
          <span class="pl-slider"></span>
        </label>
      </div>
      <p class="pl-desc">${item.description || ""}</p>
      <div class="pl-card-foot">
        <button class="btn btn-sm js-pl-open" type="button">Настройки</button>
      </div>
    `;
    card.querySelector(".js-pl-toggle")?.addEventListener("change", async (e) => {
      const next = Boolean(e.target.checked);
      e.target.disabled = true;
      try {
        await reqJson("/api/plugins/toggle", "POST", { id: item.id, enabled: next });
        await refresh();
      } catch (err) {
        e.target.checked = !next;
        toast(err.message, true);
      } finally {
        e.target.disabled = false;
      }
    });
    card.querySelector(".js-pl-open")?.addEventListener("click", () => openDetailModal(item));
    return card;
  }

  function render() {
    if (!dataState) return;
    const plist = Array.isArray(dataState.plugins) ? dataState.plugins : [];
    updateHeaderStats();

    const mount = $("plRootMount");
    if (mount) {
      const activeTag = document.activeElement?.dataset?.dspKey;
      const existingDsp = mount.querySelector('[data-plugin-id="dsp"]');
      const dspPlugin = plist.find((p) => p.uiMode === "dsp" || p.id === "dsp");

      if (dspPlugin && existingDsp) {
        syncDspDomValues(existingDsp, dspPlugin);
      } else {
        mount.replaceChildren();
        if (dspPlugin) mount.appendChild(buildDspStudioCard(dspPlugin));
        if (activeTag) mount.querySelector(`[data-dsp-key="${activeTag}"]`)?.focus();
      }
    }

    const customSec = $("plCustomSection");
    const customGrid = $("plCustomGrid");
    if (customSec && customGrid) {
      const customs = plist.filter((p) => p.id !== "dsp");
      customGrid.replaceChildren();
      customSec.style.display = customs.length ? "block" : "none";
      customs.forEach((p) => customGrid.appendChild(buildGenericPluginCard(p)));
    }

    if (currentModalPluginId && $("pluginDetailModal")?.style.display === "flex") {
      const updated = plist.find((p) => p.id === currentModalPluginId);
      if (updated) bindDetailModal(updated);
    }
  }

  function bindDetailModal(pl) {
    currentModalPluginId = pl.id;
    $("plModalTitle").textContent = (pl.icon && !pl.icon.startsWith("/") ? pl.icon + " " : "") + (pl.name || pl.id);
    $("plModalBadge").textContent = "v" + (pl.version || "1.0.0");
    $("plModalSub").textContent = `ID: ${pl.id} · Автор: ${pl.author || "Local"}`;
    $("plModalDesc").textContent = pl.description || "";
    $("plModalEnabledSwitch").checked = Boolean(pl.enabled);
    $("btnPlUninstall").style.display = pl.builtin ? "none" : "inline-flex";

    const toolsRow = $("plModalToolsRow");
    toolsRow.replaceChildren();
    (pl.tools || []).forEach((t) => {
      const span = document.createElement("span");
      span.className = "pl-tag tool";
      span.textContent = "Голос: " + t;
      toolsRow.appendChild(span);
    });

    const settingsBox = $("plModalSettingsBox");
    settingsBox.replaceChildren();
    const schema = Array.isArray(pl.settingsSchema) ? pl.settingsSchema : [];
    const curSettings = pl.settings || {};
    $("btnPlSaveSettings").style.display = schema.length ? "inline-flex" : "none";
    if (schema.length) {
      schema.forEach((f) => {
        const row = document.createElement("div");
        row.className = f.type === "bool" ? "form-row toggle-row" : "form-row";
        const lbl = document.createElement("label");
        lbl.textContent = f.label || f.key;
        row.appendChild(lbl);
        const val = curSettings[f.key] ?? f.default ?? "";
        let inp;
        if (f.type === "bool") {
          inp = document.createElement("input");
          inp.type = "checkbox";
          inp.checked = Boolean(val);
        } else {
          inp = document.createElement("input");
          inp.type = f.type === "secret" ? "password" : (f.type === "number" ? "number" : "text");
          inp.value = f.type === "secret" ? "" : String(val);
          if (f.type === "number") {
            if (typeof f.min === "number") inp.min = String(f.min);
            if (typeof f.max === "number") inp.max = String(f.max);
            inp.step = typeof f.step === "number" ? String(f.step) : "1";
          }
        }
        inp.dataset.plSettingKey = f.key;
        inp.dataset.plSettingType = f.type || "string";
        row.appendChild(inp);
        settingsBox.appendChild(row);
      });
    }

    const curve = pl.runtime && Array.isArray(pl.runtime.curve) ? pl.runtime.curve : null;
    if (curve && curve.length) {
      const fmt = (v) => (Number(v) || 0).toFixed(1).replace("-", "−");
      const box = document.createElement("div");
      box.className = "form-row";
      const lbl = document.createElement("label");
      lbl.textContent = "Громкость динамиков: обычная → с плагином (дБ от максимума)";
      const txt = document.createElement("div");
      txt.className = "pl-meta";
      txt.style.lineHeight = "1.6";
      txt.textContent = curve.map((r) => `${r.pct}%: ${fmt(r.stockDb)} → ${fmt(r.pluginDb)}`).join(" · ");
      box.appendChild(lbl);
      box.appendChild(txt);
      settingsBox.appendChild(box);
    }

    const actBox = $("plModalActionsBox");
    actBox.replaceChildren();
    (pl.actions || []).forEach((a) => {
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = "btn btn-sm btn-accent";
      btn.textContent = a.label || a.id;
      btn.style.marginRight = "6px";
      btn.addEventListener("click", async () => {
        try {
          const out = await reqJson("/api/plugins/action", "POST", { id: pl.id, actionId: a.id, args: {} });
          $("plModalResult").style.display = "block";
          $("plModalResult").textContent = JSON.stringify(out, null, 2);
        } catch (err) {
          $("plModalResult").style.display = "block";
          $("plModalResult").textContent = "Ошибка: " + err.message;
        }
      });
      actBox.appendChild(btn);
    });
  }

  function openDetailModal(pl) {
    if (!pl) return;
    $("plModalResult").style.display = "none";
    bindDetailModal(pl);
    $("pluginDetailModal").style.display = "flex";
  }

  async function refresh() {
    try {
      dataState = await reqJson("/api/plugins");
      render();
    } catch (err) {
      toast("Ошибка загрузки плагинов: " + err.message, true);
    }
  }

  $("btnPluginImportOpen")?.addEventListener("click", () => {
    $("pluginImportModal").style.display = "flex";
  });
  $("btnPlImportClose")?.addEventListener("click", () => { $("pluginImportModal").style.display = "none"; });
  $("btnPlImportCloseFoot")?.addEventListener("click", () => { $("pluginImportModal").style.display = "none"; });
  $("btnPlDetailClose")?.addEventListener("click", () => { $("pluginDetailModal").style.display = "none"; });
  $("btnPlDetailCloseFoot")?.addEventListener("click", () => { $("pluginDetailModal").style.display = "none"; });

  $("btnPlInstallJson")?.addEventListener("click", async () => {
    const raw = ($("plCustomJsonInput")?.value || "").trim();
    if (!raw) return toast("Вставьте JSON манифест", true);
    let manifest;
    try { manifest = JSON.parse(raw); } catch { return toast("Некорректный JSON", true); }
    try {
      const r = await reqJson("/api/plugins/install", "POST", { manifest });
      toast("Установлен модуль: " + (r.id || "ok"));
      $("pluginImportModal").style.display = "none";
      await refresh();
    } catch (err) {
      toast(err.message, true);
    }
  });

  $("plModalEnabledSwitch")?.addEventListener("change", async (e) => {
    if (!currentModalPluginId) return;
    const next = e.target.checked;
    try {
      await reqJson("/api/plugins/toggle", "POST", { id: currentModalPluginId, enabled: next });
      await refresh();
    } catch (err) {
      e.target.checked = !next;
      toast(err.message, true);
    }
  });

  $("btnPlSaveSettings")?.addEventListener("click", async () => {
    if (!currentModalPluginId) return;
    const settings = {};
    $("plModalSettingsBox").querySelectorAll("[data-pl-setting-key]").forEach((el) => {
      const k = el.dataset.plSettingKey;
      const t = el.dataset.plSettingType;
      if (t === "bool") settings[k] = el.checked;
      else if (t === "number") settings[k] = Number(el.value || 0);
      else settings[k] = el.value;
    });
    try {
      await reqJson("/api/plugins/settings", "POST", { id: currentModalPluginId, settings });
      toast("Настройки сохранены");
      await refresh();
    } catch (err) {
      toast(err.message, true);
    }
  });

  $("btnPlUninstall")?.addEventListener("click", async () => {
    if (!currentModalPluginId) return;
    if (!confirm("Удалить модуль " + currentModalPluginId + "?")) return;
    try {
      await reqJson("/api/plugins/uninstall", "POST", { id: currentModalPluginId });
      $("pluginDetailModal").style.display = "none";
      toast("Модуль удалён");
      await refresh();
    } catch (err) {
      toast(err.message, true);
    }
  });

  window.osPlugins = { refresh };
  if (tabEl.classList.contains("active")) refresh();
})();
