(() => {
  "use strict";

  const byId = (id) => document.getElementById(id);
  const tv = new URLSearchParams(location.search).get("tv") === "1";
  document.body.classList.toggle("spotify-tv", tv);

  let section = "discover";
  let loggedIn = false;
  let currentTrack = null;
  let currentItems = [];
  let playlistReturnItems = null;
  let seekDrag = false;
  let pollTimer = null;
  let visible = document.visibilityState !== "hidden";
  let refreshPending = false;
  let browseSeq = 0;

  async function api(path, body) {
    const opts = body === undefined ? {} : {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(body),
    };
    const r = await fetch(path, opts);
    const data = await r.json().catch(() => ({}));
    if (!r.ok || data.ok === false) throw new Error(data.error || "Ошибка запроса к SoundCloud");
    return data;
  }

  function reportHeight() {
    if (parent !== window) {
      parent.postMessage({ type: "openstation-sc-height", height: document.documentElement.scrollHeight }, location.origin);
    }
  }

  function showNotice(msg) {
    byId("scNotice").textContent = msg || "";
    byId("scNotice").hidden = !msg;
    reportHeight();
  }

  function fmtTime(ms) {
    const s = Math.floor(Math.max(0, ms || 0) / 1000);
    return Math.floor(s / 60) + ":" + String(s % 60).padStart(2, "0");
  }

  function renderPlayback(music) {
    const isSc = music && music.sourceType === "soundcloud" && (music.playing || music.paused || music.buffering || music.title);
    if (!isSc) {
      currentTrack = null;
      byId("scTitle").textContent = "Музыка SoundCloud";
      byId("scArtist").textContent = "Тренды, поиск без входа, личная лента и лайки аккаунта.";
      byId("scCover").hidden = true;
      byId("scTrackLink").hidden = true;
      byId("scTransport").hidden = true;
      return;
    }
    currentTrack = {
      id: music.trackId || "",
      title: music.title || "",
      artist: music.artist || "",
      liked: !!music.liked,
    };
    byId("scTitle").textContent = music.title || "SoundCloud";
    byId("scArtist").textContent = (music.artist || "SoundCloud") + (music.buffering ? " · загрузка..." : "");
    const cov = music.coverUrl || "";
    const img = byId("scCover");
    if (cov) {
      if (img.getAttribute("src") !== cov) img.src = cov;
      img.hidden = false;
    } else {
      img.hidden = true;
    }
    byId("scTransport").hidden = false;
    byId("scPlayPause").textContent = music.playing ? "Пауза" : "Играть";
    if (!seekDrag) {
      const dur = Math.max(1000, music.durationMs || 1000);
      const pos = Math.min(dur, music.positionMs || 0);
      byId("scSeek").max = String(dur);
      byId("scSeek").value = String(pos);
      byId("scPosition").textContent = fmtTime(pos);
      byId("scDuration").textContent = fmtTime(dur);
    }
    const heart = byId("scLikeBtn").querySelector("img");
    if (heart) heart.src = music.liked ? "/sprites/heart_fill.svg" : "/sprites/heart.svg";
    reportHeight();
  }

  function renderAccount(st) {
    loggedIn = !!(st && st.loggedIn);
    byId("scLogin").hidden = loggedIn;
    byId("scLinked").hidden = !loggedIn;
    if (loggedIn) {
      byId("scUserName").textContent = st.fullName || st.username || "Аккаунт SoundCloud";
      byId("scUserSub").textContent = "@" + (st.username || "") + " · лайки, лента и плейлисты активны";
      const av = byId("scAvatar");
      if (st.avatarUrl) { av.src = st.avatarUrl; av.hidden = false; } else { av.hidden = true; }
    }
    reportHeight();
  }

  function renderItems(items) {
    currentItems = Array.isArray(items) ? items : [];
    const list = byId("scList");
    list.replaceChildren();
    byId("scEmpty").hidden = currentItems.length > 0;
    currentItems.forEach((item, idx) => {
      const row = document.createElement("div");
      row.className = "sp-result";
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = "sp-item";
      if (item.artworkUrl) {
        const im = document.createElement("img");
        im.src = item.artworkUrl;
        im.alt = "";
        im.loading = "lazy";
        btn.appendChild(im);
      } else {
        const ph = document.createElement("span");
        ph.className = "sp-art-placeholder";
        btn.appendChild(ph);
      }
      const txt = document.createElement("span");
      txt.className = "sp-item-text";
      const tEl = document.createElement("strong");
      tEl.textContent = item.title || "Без названия";
      const sEl = document.createElement("span");
      sEl.className = "hint";
      if (item.kind === "playlist") {
        sEl.textContent = (item.artist || "SoundCloud") + (item.trackCount ? ` · ${item.trackCount} треков` : "");
      } else {
        const tag = item.drmProtected ? " · Go+ DRM" : (item.snip ? " · фрагмент" : "");
        sEl.textContent = (item.artist || "SoundCloud") + (item.durationMs ? ` · ${fmtTime(item.durationMs)}` : "") + tag;
      }
      txt.append(tEl, sEl);
      btn.appendChild(txt);
      btn.addEventListener("click", () => {
        if (item.kind === "playlist") {
          playlistReturnItems = currentItems;
          openPlaylist(item.id, item.title);
        } else {
          playFromIndex(idx);
        }
      });
      row.appendChild(btn);
      list.appendChild(row);
    });
    reportHeight();
  }

  async function openPlaylist(id, title) {
    const seq = ++browseSeq;
    showNotice("");
    try {
      byId("scPlBackRow").hidden = false;
      byId("scPlTitle").textContent = title || "Плейлист";
      const r = await api("/api/music/soundcloud/browse", { section: "playlist", id });
      if (seq !== browseSeq) return;
      renderItems(r.items);
    } catch (e) {
      if (seq !== browseSeq) return;
      showNotice(e.message);
    }
  }

  async function playFromIndex(idx) {
    showNotice("");
    const tr = currentItems[idx];
    if (!tr || !tr.playable) {
      showNotice("Этот трек защищён DRM (SoundCloud Go+) или недоступен.");
      return;
    }
    const queue = [];
    for (let i = idx; i < currentItems.length && queue.length < 30; i++) {
      if (currentItems[i].kind === "track" && currentItems[i].playable) queue.push(currentItems[i]);
    }
    try {
      await api("/api/music/soundcloud/command", {
        action: "play",
        track: tr,
        queue,
        sourceLabel: section === "likes" ? "SoundCloud · Лайки" : (section === "feed" ? "SoundCloud · Лента" : "SoundCloud")
      });
      setTimeout(refreshStatus, 250);
    } catch (e) {
      showNotice(e.message);
    }
  }

  async function loadSection(sec) {
    const seq = ++browseSeq;
    section = sec;
    playlistReturnItems = null;
    byId("scPlBackRow").hidden = true;
    document.querySelectorAll("#scSections [data-sec]").forEach((b) => {
      const active = b.dataset.sec === sec;
      b.classList.toggle("active", active);
      b.setAttribute("aria-pressed", String(active));
    });
    showNotice("");
    if (sec === "search") {
      if (!byId("scQuery").value.trim()) {
        byId("scQuery").focus();
        return;
      }
      return runSearch();
    }
    if ((sec === "likes" || sec === "feed") && !loggedIn) {
      renderItems([]);
      byId("scAccount").hidden = false;
      showNotice("Войдите в аккаунт SoundCloud выше, чтобы открыть лайки и ленту подписок.");
      return;
    }
    try {
      const r = await api("/api/music/soundcloud/browse", { section: sec });
      if (seq !== browseSeq) return;
      renderItems(r.items);
    } catch (e) {
      if (seq !== browseSeq) return;
      showNotice(e.message);
      renderItems([]);
    }
  }

  async function runSearch() {
    const q = byId("scQuery").value.trim();
    if (!q) return;
    const seq = ++browseSeq;
    showNotice("");
    section = "search";
    document.querySelectorAll("#scSections [data-sec]").forEach((b) => {
      const active = b.dataset.sec === "search";
      b.classList.toggle("active", active);
      b.setAttribute("aria-pressed", String(active));
    });
    try {
      const r = await api("/api/music/soundcloud/browse", { section: "search", query: q });
      if (seq !== browseSeq) return;
      renderItems(r.items);
    } catch (e) {
      if (seq !== browseSeq) return;
      showNotice(e.message);
    }
  }

  async function refreshStatus() {
    if (refreshPending) return;
    refreshPending = true;
    try {
      const [sc, sys] = await Promise.all([
        api("/api/music/soundcloud/status"),
        api("/api/status").catch(() => ({}))
      ]);
      renderAccount(sc);
      renderPlayback(sys.music || {});
    } catch (_) {} finally {
      refreshPending = false;
    }
  }

  byId("scSections").addEventListener("click", (e) => {
    const b = e.target.closest("[data-sec]");
    if (b) loadSection(b.dataset.sec);
  });
  byId("scSearchForm").addEventListener("submit", (e) => { e.preventDefault(); runSearch(); });
  byId("scPlBack").addEventListener("click", () => {
    byId("scPlBackRow").hidden = true;
    if (playlistReturnItems) renderItems(playlistReturnItems);
  });
  byId("scAccountToggle").addEventListener("click", () => {
    byId("scAccount").hidden = !byId("scAccount").hidden;
    reportHeight();
  });
  byId("scAuthForm").addEventListener("submit", async (e) => {
    e.preventDefault();
    showNotice("");
    const tok = byId("scTokenInput").value.trim();
    if (!tok) return;
    try {
      const r = await api("/api/music/soundcloud/auth", { oauthToken: tok });
      byId("scTokenInput").value = "";
      renderAccount(r);
      showNotice("Аккаунт SoundCloud подключён!");
      if (section === "likes" || section === "feed" || section === "playlists") loadSection(section);
    } catch (err) {
      showNotice(err.message);
    }
  });
  byId("scLogout").addEventListener("click", async () => {
    try {
      const r = await api("/api/music/soundcloud/auth", { action: "logout" });
      renderAccount(r);
      showNotice("Вышли из аккаунта SoundCloud.");
    } catch (err) {
      showNotice(err.message);
    }
  });
  byId("scTvSignIn").addEventListener("click", async () => {
    if (window.OpenStationScBridge && typeof window.OpenStationScBridge.openSignIn === "function") {
      window.OpenStationScBridge.openSignIn();
      return;
    }
    try {
      await api("/api/music/command", { cmd: "launch_sc_login" });
      showNotice("Окно входа SoundCloud открыто на экране ТВ.");
    } catch (err) {
      showNotice(err.message);
    }
  });
  byId("scPlayWave").addEventListener("click", async () => {
    showNotice("");
    try {
      await api("/api/music/soundcloud/command", { action: "play_wave" });
      setTimeout(refreshStatus, 250);
    } catch (err) {
      showNotice(err.message);
    }
  });
  document.querySelectorAll("[data-sc-act]").forEach((b) => {
    b.addEventListener("click", async () => {
      try {
        await api("/api/music/soundcloud/command", { action: b.dataset.scAct });
        setTimeout(refreshStatus, 180);
      } catch (err) {
        showNotice(err.message);
      }
    });
  });
  byId("scLikeBtn").addEventListener("click", async () => {
    if (!currentTrack || !currentTrack.id) return;
    if (!loggedIn) {
      byId("scAccount").hidden = false;
      showNotice("Войдите в аккаунт SoundCloud, чтобы ставить лайки.");
      return;
    }
    try {
      await api("/api/music/soundcloud/command", {
        action: currentTrack.liked ? "unlike" : "like",
        trackId: currentTrack.id,
      });
      setTimeout(refreshStatus, 180);
    } catch (err) {
      showNotice(err.message);
    }
  });
  const seek = byId("scSeek");
  seek.addEventListener("pointerdown", () => { seekDrag = true; });
  seek.addEventListener("pointerup", () => { seekDrag = false; });
  seek.addEventListener("pointercancel", () => { seekDrag = false; });
  seek.addEventListener("input", () => {
    const ms = parseInt(seek.value, 10) || 0;
    const posEl = byId("scPosition");
    if (posEl && typeof fmtMs === "function") posEl.textContent = fmtMs(ms);
  });
  seek.addEventListener("change", async () => {
    seekDrag = false;
    try {
      await api("/api/music/soundcloud/command", { action: "seek", positionMs: parseInt(seek.value, 10) || 0 });
    } catch (_) {}
  });

  document.addEventListener("visibilitychange", () => {
    visible = document.visibilityState !== "hidden";
    if (visible) refreshStatus();
  });

  window.scVisible = (active) => {
    visible = !!active;
    if (visible) refreshStatus();
  };
  window.scRefresh = refreshStatus;

  window.addEventListener("message", (ev) => {
    if (ev.origin !== location.origin || !ev.data) return;
    if (ev.data.type === "openstation-sc-visibility") {
      visible = !!ev.data.active;
      if (visible) refreshStatus();
    }
  });

  refreshStatus().then(() => loadSection("discover"));
  pollTimer = setInterval(() => { if (visible) refreshStatus(); }, 1800);
})();
