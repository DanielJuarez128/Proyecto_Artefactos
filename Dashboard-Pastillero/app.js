import { initializeApp } from
  "https://www.gstatic.com/firebasejs/12.6.0/firebase-app.js";

import {
  getAuth,
  signInWithEmailAndPassword,
  signOut,
  onAuthStateChanged
} from "https://www.gstatic.com/firebasejs/12.6.0/firebase-auth.js";

import {
  getDatabase,
  ref,
  onValue, set, serverTimestamp
} from "https://www.gstatic.com/firebasejs/12.6.0/firebase-database.js";

// CONFIGURACION FIREBASE
const firebaseConfig = {
  apiKey: "",
  authDomain: "pastillero-inteligente-5039a.firebaseapp.com",
  databaseURL: "https://pastillero-inteligente-5039a-default-rtdb.firebaseio.com",
  projectId: "pastillero-inteligente-5039a",
  storageBucket: "pastillero-inteligente-5039a.firebasestorage.app",
  messagingSenderId: "11967697664",
  appId: "1:11967697664:web:5014c46d2e05279c73d9e5",
  measurementId: "G-FPPLKW9MX1"
};

const app = initializeApp(firebaseConfig);
const auth = getAuth(app);
const db = getDatabase(app);

const login = document.getElementById("login");
const dashboard = document.getElementById("dashboard");
const loginForm = document.getElementById("loginForm");
const loginError = document.getElementById("loginError");

let emotionChart = null;
let unsubscribeEmotions = null;
let unsubscribeEmails = null;

const labels = {
  bien: "Me siento bien",
  regular: "Me siento regular",
  mal: "Me siento mal",
  efecto: "El medicamento me cayó mal"
};

// Acepta los nombres actuales y los que usaremos con ESP32
function normalizeEmotion(value) {
  if (typeof value !== "string") return null;

  const emotion = value.trim().toLowerCase();

  const aliases = {
    bien: "bien",
    verde: "bien",
    regular: "regular",
    amarillo: "regular",
    mal: "mal",
    rojo: "mal",
    efecto: "efecto",
    azul: "efecto"
  };

  return aliases[emotion] || null;
}

// Acepta timestamp o fecha y hora separadas
function getRecordDate(item) {
  if (item.timestamp !== undefined &&
    item.timestamp !== null) {
    const date = new Date(
      typeof item.timestamp === "number" &&
        item.timestamp < 100000000000
        ? item.timestamp * 1000
        : item.timestamp
    );

    if (!isNaN(date.getTime())) return date;
  }

  if (item.fecha) {
    const date = new Date(
      `${item.fecha}T${item.hora || "00:00"}`
    );

    if (!isNaN(date.getTime())) return date;
  }

  return null;
}

function formatDate(item) {
  const date = getRecordDate(item);

  if (date) {
    return date.toLocaleString("es-SV");
  }

  if (item.fecha) {
    return `${item.fecha} ${item.hora || ""}`;
  }

  return "Sin fecha";
}

function sortRecords(records) {
  return records.sort((a, b) => {
    const dateA = getRecordDate(a)?.getTime() || 0;
    const dateB = getRecordDate(b)?.getTime() || 0;
    return dateB - dateA;
  });
}

function addCell(row, value) {
  const cell = row.insertCell();
  cell.textContent = String(value ?? "");
}

function showEmpty(tbody, columns) {
  const row = tbody.insertRow();
  const cell = row.insertCell();
  cell.colSpan = columns;
  cell.textContent = "Sin registros";
}

function drawChart(counts) {
  const canvas = document.getElementById("emotionChart");

  if (emotionChart) {
    emotionChart.destroy();
  }

  emotionChart = new Chart(canvas, {
    type: "doughnut",
    data: {
      labels: Object.values(labels),
      datasets: [{
        data: [
          counts.bien,
          counts.regular,
          counts.mal,
          counts.efecto
        ],
        backgroundColor: [
          "#22c55e",
          "#eab308",
          "#ef4444",
          "#3b82f6"
        ]
      }]
    },
    options: {
      responsive: true,
      maintainAspectRatio: false,
      plugins: {
        legend: {
          position: "top"
        }
      }
    }
  });
}

// HISTORIAL DE EMOCIONES
function loadEmotions() {
  unsubscribeEmotions = onValue(
    ref(db, "emociones"),
    snapshot => {
      const data = snapshot.val() || {};

      const counts = {
        bien: 0,
        regular: 0,
        mal: 0,
        efecto: 0
      };

      const tbody =
        document.getElementById("emotionHistory");

      tbody.replaceChildren();

      const records = sortRecords(
        Object.values(data).filter(
          item => item && typeof item === "object"
        )
      );

      records.forEach(item => {
        const emotion = normalizeEmotion(
          item.emocion ?? item.estado
        );

        if (!emotion) return;

        counts[emotion]++;

        const row = tbody.insertRow();

        addCell(row, formatDate(item));
        addCell(row, labels[emotion]);
      });

      if (!tbody.rows.length) {
        showEmpty(tbody, 2);
      }

      Object.keys(counts).forEach(key => {
        document.getElementById(key).textContent =
          counts[key];
      });

      drawChart(counts);

      console.log("Emociones cargadas:", counts);
    },
    error => {
      console.error("Error leyendo emociones:", error);
    }
  );
}

// HISTORIAL DE CORREOS
function loadEmails() {
  unsubscribeEmails = onValue(
    ref(db, "correos"),
    snapshot => {
      const data = snapshot.val() || {};

      const tbody =
        document.getElementById("emailHistory");

      tbody.replaceChildren();

      const records = sortRecords(
        Object.values(data).filter(
          item => item && typeof item === "object"
        )
      );

      records.forEach(item => {
        const row = tbody.insertRow();

        addCell(row, formatDate(item));

        addCell(
          row,
          item.motivo || item.tipo || "Notificación"
        );

        addCell(
          row,
          item.estado || "Desconocido"
        );
      });

      if (!tbody.rows.length) {
        showEmpty(tbody, 3);
      }

      console.log("Correos cargados:", records.length);
    },
    error => {
      console.error("Error leyendo correos:", error);
    }
  );
}

// INICIO DE SESION
loginForm.addEventListener("submit", async event => {
  event.preventDefault();

  loginError.textContent = "";

  try {
    await signInWithEmailAndPassword(
      auth,
      document.getElementById("email").value,
      document.getElementById("password").value
    );
  } catch (error) {
    console.error("Error de autenticación:", error);

    loginError.textContent =
      "No se pudo iniciar sesión. Revisa tus credenciales.";
  }
});

// CERRAR SESION
document.getElementById("logoutBtn")
  .addEventListener("click", () => signOut(auth));


const ADMIN_UID = ["Hu1gxhA9t3fcvveTVbZAdOJybZI3", "GmYWiWqr4xRz0rGvc6ZeIqsMrau1"];
const medKeys = ['lunes', 'martes', 'miercoles', 'jueves', 'viernes', 'sabado', 'domingo'];
const medDays = ['Lunes', 'Martes', 'Miércoles', 'Jueves', 'Viernes', 'Sábado', 'Domingo'];
const el = id => document.getElementById(id);
let medUnsubs = [], medPlan = null, medEvents = {}, medReady = false, eventsReady = false;
function medInput() { return { nombre: el('medName').value.trim(), tomas: Number(el('medTimes').value), dosis: Number(el('medDose').value), cantidades: Object.fromEntries(medKeys.map(k => [k, Number(el('med-' + k).value)])) }; }
function medTotal(p) { return Object.values(p.cantidades).reduce((a, b) => a + b, 0); }
function previewMed() { const p = medInput(); el('medPreview').textContent = `Total: ${medTotal(p)} pastillas. Duración inicial estimada: ${p.tomas * p.dosis > 0 ? (medTotal(p) / (p.tomas * p.dosis)).toFixed(2) : '—'} días.`; }
el('medForm').addEventListener('input', previewMed);
function renderMed() {
  const rows = el('medRows'), summary = el('medSummary'); rows.replaceChildren(); summary.replaceChildren();
  if (!medReady || !eventsReady || !medPlan) return;
  const p = medPlan, counts = Object.fromEntries(medKeys.map(k => [k, 0]));
  Object.values(medEvents).forEach(e => { if (e && Object.hasOwn(counts, e.dia) && typeof e.timestamp === 'number' && e.timestamp > p.inicio) counts[e.dia]++; });
  let remaining = 0, openings = 0;
  medKeys.forEach((k, i) => { const n = p.cantidades[k], a = counts[k], r = Math.max(0, n - a * p.dosis); remaining += r; openings += a; const row = rows.insertRow();[medDays[i], n, a, r, a > Math.floor(n / p.dosis) ? 'Aperturas excesivas' : n === 0 ? 'Sin carga' : r === 0 ? 'Agotado' : r < p.dosis ? 'Dosis incompleta' : 'Disponible'].forEach(v => addCell(row, v)); });
  const metrics = [['Medicamento', p.nombre], ['Pastillas iniciales', medTotal(p)], ['Restantes estimadas', remaining], ['Aperturas', openings], ['Días restantes estimados', (remaining / (p.tomas * p.dosis)).toFixed(2)], ['Inventario', remaining === 0 ? 'Agotado' : remaining <= p.tomas * p.dosis ? 'Bajo' : 'Disponible']];
  metrics.forEach(([k, v]) => { const d = document.createElement('div'); d.className = 'med-metric'; d.textContent = k; const s = document.createElement('strong'); s.textContent = v; d.append(s); summary.append(d); });
}
function stopMed() { medUnsubs.forEach(fn => fn()); medUnsubs = []; medPlan = null; medEvents = {}; medReady = false; eventsReady = false; el('medSave').disabled = true; el('medForm').reset(); previewMed(); renderMed(); }
function loadMed() {
  el('medStatus').textContent = 'Cargando inventario...';
  medUnsubs.push(onValue(ref(db, 'medicamento'), s => { medPlan = s.val(); medReady = true; el('medSave').disabled = false; if (medPlan) { el('medName').value = medPlan.nombre; el('medTimes').value = medPlan.tomas; el('medDose').value = medPlan.dosis; medKeys.forEach(k => el('med-' + k).value = medPlan.cantidades[k]); } previewMed(); el('medStatus').textContent = medPlan ? 'Carga activa. Guardar una nueva carga reinicia el conteo estimado.' : 'Sin medicamento registrado.'; renderMed(); }, e => { medReady = false; el('medSave').disabled = true; el('medStatus').textContent = 'No se pudo leer el medicamento: ' + e.code; renderMed(); }));
  medUnsubs.push(onValue(ref(db, 'aperturas'), s => { medEvents = s.val() || {}; eventsReady = true; renderMed(); }, e => { eventsReady = false; el('medStatus').textContent = 'No se pudieron leer las aperturas: ' + e.code; renderMed(); }));
}
el('medForm').addEventListener('submit', async e => { e.preventDefault(); if (auth.currentUser?.uid !== ADMIN_UID || !medReady) return; const p = medInput(); if (!p.nombre || !medTotal(p)) { el('medStatus').textContent = 'Ingresa un medicamento y al menos una pastilla.'; return; } if (medPlan && !confirm('¿Registrar una nueva carga y reiniciar el conteo de aperturas?')) return; el('medSave').disabled = true; try { await set(ref(db, 'medicamento'), { ...p, inicio: serverTimestamp() }); } catch (e) { el('medStatus').textContent = 'Error al guardar: ' + e.code; } finally { el('medSave').disabled = !medReady; } });
previewMed();

// RECORDATORIOS P1
let remUnsub = null, remReady = false, remDirty = false, remSaving = false;
let remRemote = null;
const remTimePattern = /^([01][0-9]|2[0-3]):[0-5][0-9]$/;
function addReminderTime(value = '') {
  const row = document.createElement('div'); row.className = 'rem-row';
  const input = document.createElement('input'); input.type = 'time'; input.required = true;
  input.value = value; input.setAttribute('aria-label', 'Hora de medicación');
  const remove = document.createElement('button'); remove.type = 'button';
  remove.className = 'rem-remove'; remove.textContent = 'Eliminar';
  remove.addEventListener('click', () => { row.remove(); remDirty = true; });
  row.append(input, remove); el('remTimes').append(row);
}
function showReminders(data) {
  el('remActive').checked = data?.activo === true;
  const interval = Number(data?.intervalo ?? 5);
  if (![...el('remInterval').options].some(o => Number(o.value) === interval) && Number.isInteger(interval) && interval >= 5 && interval <= 15) {
    el('remInterval').add(new Option(`${interval} minutos`, String(interval)));
  }
  el('remInterval').value = String(interval);
  el('remTimes').replaceChildren();
  Object.values(data?.horarios || {}).filter(v => typeof v === 'string' && remTimePattern.test(v)).sort().forEach(addReminderTime);
  if (!el('remTimes').children.length) addReminderTime();
}
function stopReminders() {
  if (remUnsub) remUnsub(); remUnsub = null;
  remReady = false; remDirty = false; remSaving = false; remRemote = null;
  el('remFields').disabled = true; showReminders(null);
  el('remStatus').textContent = 'Cargando recordatorios...';
}
function loadReminders() {
  remUnsub = onValue(ref(db, 'recordatorios'), snapshot => {
    remRemote = snapshot.val(); remReady = true;
    el('remFields').disabled = remSaving;
    if (!remDirty && !remSaving) {
      showReminders(remRemote);
      el('remStatus').textContent = remRemote ? 'Configuración cargada desde Firebase.' : 'Sin horarios guardados.';
    }
  }, error => {
    remReady = false; el('remFields').disabled = true;
    el('remStatus').textContent = 'No se pudieron leer los recordatorios: ' + error.code;
  });
}
el('remForm').addEventListener('input', () => { remDirty = true; });
el('remAdd').addEventListener('click', () => { addReminderTime(); remDirty = true; });
el('remForm').addEventListener('submit', async event => {
  event.preventDefault();
  if (!remReady || remSaving || auth.currentUser?.uid !== ADMIN_UID) return;
  const times = [...el('remTimes').querySelectorAll('input')].map(input => input.value);
  if (!times.length || times.some(t => !remTimePattern.test(t))) {
    el('remStatus').textContent = 'Conserva al menos un horario válido, incluso si desactivas P1.'; return;
  }
  if (new Set(times).size !== times.length) {
    el('remStatus').textContent = 'No repitas horarios.'; return;
  }
  if (el('remActive').checked && (!medReady || !medPlan || times.length !== Number(medPlan.tomas))) {
    el('remStatus').textContent = 'Los horarios deben coincidir con las tomas diarias de la carga registrada. Guarda primero el medicamento si corresponde.';
    return;
  }
  const intervalo = Number(el('remInterval').value);
  if (!Number.isInteger(intervalo) || intervalo < 5 || intervalo > 15) return;
  const data = { activo: el('remActive').checked, intervalo, horarios: Object.fromEntries(times.sort().map((t, i) => [`hora${i + 1}`, t])) };
  remSaving = true; el('remFields').disabled = true;
  el('remStatus').textContent = 'Guardando configuración...';
  try {
    await set(ref(db, 'recordatorios'), data);
    if (auth.currentUser?.uid !== ADMIN_UID) return;
    remDirty = false; showReminders(data);
    el('remStatus').textContent = 'Configuración guardada en Firebase. El ESP32 la consultará automáticamente.';
  } catch (error) {
    if (auth.currentUser?.uid === ADMIN_UID) el('remStatus').textContent = 'Error al guardar: ' + error.code;
  } finally {
    remSaving = false; el('remFields').disabled = !remReady || auth.currentUser?.uid !== ADMIN_UID;
  }
});

// CONTROL DE AUTENTICACION
onAuthStateChanged(auth, user => {
  stopMed();
  stopReminders();
  if (user && !ADMIN_UID.includes(user.uid)) {
    dashboard.classList.add("hidden"); login.classList.remove("hidden");
    loginError.textContent = "Esta cuenta no tiene permiso para acceder al dashboard.";
    signOut(auth); return;
  }
  if (unsubscribeEmotions) {
    unsubscribeEmotions();
    unsubscribeEmotions = null;
  }

  if (unsubscribeEmails) {
    unsubscribeEmails();
    unsubscribeEmails = null;
  }

  if (user) {
    login.classList.add("hidden");
    dashboard.classList.remove("hidden");

    loadEmotions();
    loadEmails();
    loadMed();
    loadReminders();
  } else {
    dashboard.classList.add("hidden");
    login.classList.remove("hidden");
  }
});
