const state = {
  running: false,
  bpm: 120,
  beats_per_measure: 4,
  beat_unit: 4,
  beat_index: 0,
  sound_enabled: true,
  led_enabled_mask: 127,
  beep_hz: 2000,
  beep_ms: 50,
  current_led: 0,
};

const els = {
  leds: Array.from(document.querySelectorAll(".led")),
  bpmValue: document.querySelector("#bpmValue"),
  bpmRange: document.querySelector("#bpmRange"),
  bpmDown: document.querySelector("#bpmDown"),
  bpmUp: document.querySelector("#bpmUp"),
  meterSelect: document.querySelector("#meterSelect"),
  beatPosition: document.querySelector("#beatPosition"),
  beatDots: document.querySelector("#beatDots"),
  toggleRun: document.querySelector("#toggleRun"),
  soundEnabled: document.querySelector("#soundEnabled"),
  soundState: document.querySelector("#soundState"),
  beepHz: document.querySelector("#beepHz"),
  beepMs: document.querySelector("#beepMs"),
  beepSummary: document.querySelector("#beepSummary"),
  ledToggles: Array.from(document.querySelectorAll("[data-led-index]")),
  ledSummary: document.querySelector("#ledSummary"),
  connectionDot: document.querySelector("#connectionDot"),
  connectionText: document.querySelector("#connectionText"),
  wifiState: document.querySelector("#wifiState"),
  networkList: document.querySelector("#networkList"),
  scanWifi: document.querySelector("#scanWifi"),
  wifiPassword: document.querySelector("#wifiPassword"),
  saveWifi: document.querySelector("#saveWifi"),
  clearWifi: document.querySelector("#clearWifi"),
  apInfo: document.querySelector("#apInfo"),
  staInfo: document.querySelector("#staInfo"),
};

let saveTimer = 0;

function clamp(value, min, max) {
  return Math.min(max, Math.max(min, value));
}

function renderMeter() {
  els.meterSelect.value = `${state.beats_per_measure}/${state.beat_unit}`;
  els.beatPosition.textContent = `${state.beat_index + 1} / ${state.beats_per_measure}`;
  els.beatDots.replaceChildren();

  for (let index = 0; index < state.beats_per_measure; index += 1) {
    const dot = document.createElement("span");
    dot.className = "beat-dot";
    dot.classList.toggle("accent", index === 0);
    dot.classList.toggle("active", state.running && index === state.beat_index);
    els.beatDots.appendChild(dot);
  }
}

function renderSound() {
  els.soundEnabled.checked = state.sound_enabled;
  els.soundState.textContent = state.sound_enabled ? "On" : "Off";
  els.beepHz.disabled = !state.sound_enabled;
  els.beepMs.disabled = !state.sound_enabled;
}

function renderLedSettings() {
  let enabledCount = 0;

  els.ledToggles.forEach((toggle) => {
    const bit = 1 << Number.parseInt(toggle.dataset.ledIndex, 10);
    toggle.checked = (state.led_enabled_mask & bit) !== 0;
    if (toggle.checked) {
      enabledCount += 1;
    }
  });

  els.ledSummary.textContent = `${enabledCount} / ${els.ledToggles.length}`;
}

async function api(path, options = {}) {
  const response = await fetch(path, {
    headers: { "Content-Type": "application/json" },
    ...options,
  });
  if (!response.ok) {
    throw new Error(await response.text());
  }
  return response.json();
}

function applyState(next) {
  Object.assign(state, next);

  const limits = next.limits || {};
  els.bpmRange.min = limits.min_bpm ?? 40;
  els.bpmRange.max = limits.max_bpm ?? 240;
  els.beepHz.min = limits.min_beep_hz ?? 200;
  els.beepHz.max = limits.max_beep_hz ?? 5000;
  els.beepMs.min = limits.min_beep_ms ?? 10;
  els.beepMs.max = limits.max_beep_ms ?? 200;

  els.bpmValue.textContent = state.bpm;
  els.bpmRange.value = state.bpm;
  els.beepHz.value = state.beep_hz;
  els.beepMs.value = state.beep_ms;
  els.beepSummary.textContent = `${state.beep_hz} Hz · ${state.beep_ms} ms`;
  renderMeter();
  renderSound();
  renderLedSettings();

  els.leds.forEach((led, index) => {
    const enabled = (state.led_enabled_mask & (1 << index)) !== 0;
    led.classList.toggle("disabled", !enabled);
    led.classList.toggle("active", enabled && state.running && index === state.current_led);
  });

  els.toggleRun.textContent = state.running ? "Stop" : "Start";
  els.toggleRun.classList.toggle("running", state.running);

  const wifi = next.wifi || {};
  const connected = wifi.sta_status === "connected";
  els.connectionDot.classList.toggle("online", connected);
  els.connectionText.textContent = connected ? "STA" : "AP";
  els.wifiState.textContent = wifi.sta_status || "idle";
  els.apInfo.textContent = `${wifi.ap_ssid || "Matronome"} ${wifi.ap_ip || "192.168.4.1"}`;
  els.staInfo.textContent = connected ? `${wifi.sta_ssid} ${wifi.sta_ip}` : `STA ${wifi.sta_status || "idle"}`;
}

async function loadState() {
  try {
    applyState(await api("/api/state"));
  } catch (error) {
    els.connectionDot.classList.remove("online");
    els.connectionText.textContent = "OFF";
  }
}

async function pushMetronome() {
  const payload = {
    running: state.running,
    bpm: state.bpm,
    beats_per_measure: state.beats_per_measure,
    beat_unit: state.beat_unit,
    sound_enabled: state.sound_enabled,
    led_enabled_mask: state.led_enabled_mask,
    beep_hz: state.beep_hz,
    beep_ms: state.beep_ms,
  };
  applyState(await api("/api/metronome", {
    method: "POST",
    body: JSON.stringify(payload),
  }));
}

function scheduleMetronomePush() {
  window.clearTimeout(saveTimer);
  saveTimer = window.setTimeout(() => {
    pushMetronome().catch(loadState);
  }, 140);
}

function setBpm(value) {
  const min = Number.parseInt(els.bpmRange.min, 10);
  const max = Number.parseInt(els.bpmRange.max, 10);
  state.bpm = clamp(Number.parseInt(value, 10) || state.bpm, min, max);
  els.bpmValue.textContent = state.bpm;
  els.bpmRange.value = state.bpm;
  scheduleMetronomePush();
}

els.bpmRange.addEventListener("input", () => setBpm(els.bpmRange.value));
els.bpmDown.addEventListener("click", () => setBpm(state.bpm - 1));
els.bpmUp.addEventListener("click", () => setBpm(state.bpm + 1));

els.meterSelect.addEventListener("change", () => {
  const [beatsPerMeasure, beatUnit] = els.meterSelect.value.split("/").map(Number);
  state.beats_per_measure = beatsPerMeasure;
  state.beat_unit = beatUnit;
  state.beat_index = 0;
  renderMeter();
  pushMetronome().catch(loadState);
});

els.toggleRun.addEventListener("click", () => {
  state.running = !state.running;
  els.toggleRun.textContent = state.running ? "Stop" : "Start";
  els.toggleRun.classList.toggle("running", state.running);
  pushMetronome().catch(loadState);
});

els.soundEnabled.addEventListener("change", () => {
  state.sound_enabled = els.soundEnabled.checked;
  renderSound();
  pushMetronome().catch(loadState);
});

els.ledToggles.forEach((toggle) => {
  toggle.addEventListener("change", () => {
    const bit = 1 << Number.parseInt(toggle.dataset.ledIndex, 10);
    if (toggle.checked) {
      state.led_enabled_mask |= bit;
    } else {
      state.led_enabled_mask &= ~bit;
    }
    renderLedSettings();
    pushMetronome().catch(loadState);
  });
});

els.beepHz.addEventListener("input", () => {
  state.beep_hz = Number.parseInt(els.beepHz.value, 10);
  els.beepSummary.textContent = `${state.beep_hz} Hz · ${state.beep_ms} ms`;
  scheduleMetronomePush();
});

els.beepMs.addEventListener("input", () => {
  state.beep_ms = Number.parseInt(els.beepMs.value, 10);
  els.beepSummary.textContent = `${state.beep_hz} Hz · ${state.beep_ms} ms`;
  scheduleMetronomePush();
});

els.scanWifi.addEventListener("click", async () => {
  els.scanWifi.disabled = true;
  try {
    const result = await api("/api/wifi/scan");
    els.networkList.innerHTML = '<option value="">Network</option>';
    for (const network of result.networks || []) {
      const option = document.createElement("option");
      option.value = network.ssid;
      option.textContent = `${network.ssid || "(hidden)"}  ${network.rssi} dBm  ${network.auth}`;
      els.networkList.appendChild(option);
    }
  } finally {
    els.scanWifi.disabled = false;
  }
});

els.saveWifi.addEventListener("click", async () => {
  const ssid = els.networkList.value;
  const password = els.wifiPassword.value;
  if (!ssid) {
    return;
  }
  els.saveWifi.disabled = true;
  try {
    applyState(await api("/api/wifi", {
      method: "POST",
      body: JSON.stringify({ ssid, password }),
    }));
  } finally {
    els.saveWifi.disabled = false;
  }
});

els.clearWifi.addEventListener("click", async () => {
  els.clearWifi.disabled = true;
  try {
    applyState(await api("/api/wifi/clear", { method: "POST", body: "{}" }));
  } finally {
    els.clearWifi.disabled = false;
  }
});

loadState();
window.setInterval(loadState, 1200);
